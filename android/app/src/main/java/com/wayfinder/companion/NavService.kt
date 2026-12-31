package com.wayfinder.companion

import android.Manifest
import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.PendingIntent
import android.app.Service
import android.content.Intent
import android.content.pm.PackageManager
import android.content.pm.ServiceInfo
import android.os.Build
import android.os.Handler
import android.os.IBinder
import android.os.Looper
import android.util.Log
import com.wayfinder.companion.ble.TpathBleClient
import com.wayfinder.companion.data.AndroidHazardLog
import com.wayfinder.companion.data.CountryPolicy
import com.wayfinder.companion.data.DestinationResolver
import com.wayfinder.companion.data.GeocoderCountryResolver
import com.wayfinder.companion.data.GoogleRoutesClient
import com.wayfinder.companion.data.GoogleStaticMapsClient
import com.wayfinder.companion.data.HazardTracker
import com.wayfinder.companion.data.LocationProvider
import com.wayfinder.companion.data.MirrorRouteBuilder
import com.wayfinder.companion.data.MirroredTurn
import com.wayfinder.companion.data.OfflineProvider
import com.wayfinder.companion.data.OfflineRoute
import com.wayfinder.companion.data.OsmBasemapClient
import com.wayfinder.companion.data.OsmSpeedCameraClient
import com.wayfinder.companion.data.OsrmRoutesClient
import com.wayfinder.companion.data.ShareDestinationParser
import com.wayfinder.companion.data.WebMercatorMath
import com.wayfinder.companion.model.Basemap
import com.wayfinder.companion.model.Fix
import com.wayfinder.companion.model.LatLon
import com.wayfinder.companion.model.Route
import com.wayfinder.tpath.Tpath
import com.wayfinder.tpath.TpathCodec
import java.util.TimeZone
import java.util.concurrent.CopyOnWriteArraySet
import java.util.concurrent.ExecutorService
import java.util.concurrent.Executors
import java.util.concurrent.atomic.AtomicInteger

/**
 * Background navigation bridge linking Google Maps / Waze notifications and
 * 1-tap Share-to-Wayfinder destinations to the M5Stack StopWatch over TPATH/1.
 *
 * Keeps a single persistent BLE connection and location listener alive,
 * stays on Watch Standby when idle, and never sends API keys to the watch.
 */
class NavService : Service() {

    enum class Mode { IDLE, BRIDGE, MIRROR, SHARED_ROUTE, DEMO }

    data class StatusSnapshot(
        val running: Boolean,
        val mode: Mode,
        val linkState: TpathBleClient.LinkState,
        val watchState: String,
        val activeSummary: String,
        val recentLogs: List<String>,
    )

    interface Listener {
        fun onStatusChanged(snapshot: StatusSnapshot)
    }

    companion object {
        private const val TAG = "NavService"
        const val CHANNEL_ID = "trip_path_navigation"
        const val NOTIFICATION_ID = 1
        private const val MAX_LOGS = 40

        const val ACTION_START_BRIDGE = "com.wayfinder.companion.START_BRIDGE"
        const val ACTION_MIRROR_UPDATE = "com.wayfinder.companion.MIRROR_UPDATE"
        const val ACTION_MIRROR_CLEAR = "com.wayfinder.companion.MIRROR_CLEAR"
        const val ACTION_START_SHARED = "com.wayfinder.companion.START_SHARED"
        const val ACTION_CLEAR_ROUTE = "com.wayfinder.companion.CLEAR_ROUTE"
        const val ACTION_START = "com.wayfinder.companion.START"
        const val ACTION_STOP = "com.wayfinder.companion.STOP"

        const val EXTRA_API_KEY = "api_key"
        const val EXTRA_ORIGIN_LAT = "origin_lat"
        const val EXTRA_ORIGIN_LON = "origin_lon"
        const val EXTRA_DEST_LAT = "dest_lat"
        const val EXTRA_DEST_LON = "dest_lon"

        const val EXTRA_MIRROR_PKG = "mirror_pkg"
        const val EXTRA_MIRROR_MANEUVER = "mirror_maneuver"
        const val EXTRA_MIRROR_DIST_M = "mirror_dist_m"
        const val EXTRA_MIRROR_STREET = "mirror_street"
        const val EXTRA_MIRROR_REM_M = "mirror_rem_m"
        const val EXTRA_MIRROR_ETA_S = "mirror_eta_s"
        const val EXTRA_MIRROR_THEN_MANEUVER = "mirror_then_maneuver"

        const val EXTRA_SHARED_TEXT = "shared_text"
        const val EXTRA_SHARED_SUBJECT = "shared_subject"
        const val EXTRA_SHARED_URI = "shared_uri"

        const val FIX_INTERVAL_MS = 1000L
        private const val RECONNECT_DELAY_MS = 3000L
        private const val BASEMAP_REFRESH_FLOOR_MS = 15_000L
        private const val MAX_FIX_OUTBOX = 20

        private val listeners = CopyOnWriteArraySet<Listener>()
        private val stateLock = Any()
        private val logs = ArrayDeque<String>()

        @Volatile
        var isRunning: Boolean = false
            private set

        @Volatile
        private var snapshot = StatusSnapshot(
            running = false,
            mode = Mode.IDLE,
            linkState = TpathBleClient.LinkState.IDLE,
            watchState = "offline",
            activeSummary = "Not connected",
            recentLogs = emptyList(),
        )

        fun addListener(listener: Listener) {
            listeners.add(listener)
            listener.onStatusChanged(currentStatus())
        }

        fun removeListener(listener: Listener) {
            listeners.remove(listener)
        }

        fun currentStatus(): StatusSnapshot = synchronized(stateLock) { snapshot }

        private fun updateStatus(
            running: Boolean = snapshot.running,
            mode: Mode = snapshot.mode,
            linkState: TpathBleClient.LinkState = snapshot.linkState,
            watchState: String = snapshot.watchState,
            activeSummary: String = snapshot.activeSummary,
            logLine: String? = null,
        ) {
            val next = synchronized(stateLock) {
                if (logLine != null) {
                    if (logs.size >= MAX_LOGS) logs.removeFirst()
                    logs.addLast(logLine)
                }
                val s = StatusSnapshot(
                    running = running,
                    mode = mode,
                    linkState = linkState,
                    watchState = watchState,
                    activeSummary = activeSummary,
                    recentLogs = logs.toList(),
                )
                snapshot = s
                isRunning = running
                s
            }
            for (l in listeners) {
                l.onStatusChanged(next)
            }
        }
    }

    private var routeWorker: ExecutorService = Executors.newSingleThreadExecutor()
    private var basemapWorker: ExecutorService = Executors.newSingleThreadExecutor()
    private val basemapGen = AtomicInteger(0)
    private val handler = Handler(Looper.getMainLooper())
    private val osmBasemap = OsmBasemapClient()

    private var ble: TpathBleClient? = null
    private var locations: LocationProvider? = null
    private var route: Route? = null
    private var routeId = 1
    private var mapId = 1
    private var lastFixAt = 0L
    private var lastHeadingFixAt = 0L
    private var lastBasemapAtMs = 0L
    private var activeBasemapBounds: DoubleArray? = null // south, west, north, east
    private var lastBearingDeg = 0f
    private var helloAccepted = false
    private var mode: Mode = Mode.IDLE
    private var watchStateText = "offline"
    private var activeSummary = "Standby"
    private var isLongOsmRoute = false
    private var basemapRefreshing = false
    private var requestedZoom = 16
    private var sharedStartedAtMs = 0L

    // Pending actions to run after handshake completes.
    private var pendingDemo: Triple<String, LatLon, LatLon>? = null
    private var pendingShare: SharedRequest? = null
    private var pendingMirrorTurn: MirroredTurn? = null
    private var lastMirrorTurn: MirroredTurn? = null
    private var lastMirrorAtMs = 0L

    // Demo / offline state.
    private var offline: OfflineProvider? = null
    private var syntheticAlong = 0.0

    private val hazards = HazardTracker(
        source = OsmSpeedCameraClient(),
        policy = CountryPolicy(),
        log = AndroidHazardLog("HazardTracker"),
    )

    private val countries by lazy { GeocoderCountryResolver(applicationContext) }

    private data class SharedRequest(
        val text: String?,
        val subject: String?,
        val uri: String?,
        val apiKey: String,
    )

    override fun onCreate() {
        super.onCreate()
        createNotificationChannel()
    }

    override fun onBind(intent: Intent?): IBinder? = null

    override fun onStartCommand(intent: Intent?, flags: Int, startId: Int): Int {
        if (intent == null) {
            stopSelf()
            return START_NOT_STICKY
        }
        when (intent.action) {
            ACTION_STOP -> {
                stopEverything()
                stopSelf()
                return START_NOT_STICKY
            }

            ACTION_CLEAR_ROUTE -> {
                clearActiveRoute(Mode.BRIDGE, "Standby — open Google Maps or Share")
            }

            ACTION_MIRROR_CLEAR -> {
                if (mode == Mode.MIRROR) {
                    clearActiveRoute(Mode.BRIDGE, "Standby — navigation ended")
                }
            }

            ACTION_START_BRIDGE -> {
                if (!enterForeground("Connecting to watch")) return START_NOT_STICKY
                ensureConnected()
                if (mode == Mode.IDLE) {
                    setMode(Mode.BRIDGE, "Standby — auto-mirror ready")
                }
            }

            ACTION_MIRROR_UPDATE -> {
                val turn = readMirrorTurn(intent) ?: return START_NOT_STICKY
                // Allow a new Google Maps/Waze trip to supersede DEMO or an older
                // shared route (ignore only within 8s of launching a fresh Share).
                if (mode == Mode.SHARED_ROUTE &&
                    System.currentTimeMillis() - sharedStartedAtMs < 8_000L
                ) {
                    return START_NOT_STICKY
                }
                if (mode == Mode.SHARED_ROUTE || mode == Mode.DEMO) {
                    stopDemoTicker()
                    offline = null
                    basemapGen.incrementAndGet()
                    ble?.dropPendingBasemap()
                    activeBasemapBounds = null
                    sendRouteClear()
                }
                if (!enterForeground("${turn.distanceM} m · ${turn.street}")) return START_NOT_STICKY
                ensureConnected()
                handleMirrorUpdate(turn)
            }

            ACTION_START_SHARED -> {
                val req = SharedRequest(
                    text = intent.getStringExtra(EXTRA_SHARED_TEXT),
                    subject = intent.getStringExtra(EXTRA_SHARED_SUBJECT),
                    uri = intent.getStringExtra(EXTRA_SHARED_URI),
                    apiKey = intent.getStringExtra(EXTRA_API_KEY).orEmpty().trim(),
                )
                if (!enterForeground("Planning shared route")) return START_NOT_STICKY
                ensureConnected()
                basemapGen.incrementAndGet()
                ble?.dropPendingBasemap()
                if (mode == Mode.MIRROR || mode == Mode.DEMO || mode == Mode.SHARED_ROUTE) {
                    sendRouteClear()
                }
                stopDemoTicker()
                offline = null
                lastMirrorTurn = null
                pendingMirrorTurn = null
                pendingDemo = null
                activeBasemapBounds = null
                sharedStartedAtMs = System.currentTimeMillis()
                pendingShare = req
                setMode(Mode.SHARED_ROUTE, "Resolving shared destination...")
                if (helloAccepted && ble?.state == TpathBleClient.LinkState.CONNECTED) {
                    val toRun = pendingShare
                    pendingShare = null
                    if (toRun != null) {
                        sendSessionSetup(offrouteM = 60)
                        routeWorker.execute { runSharedRoute(toRun) }
                    }
                }
            }

            ACTION_START -> {
                val apiKey = intent.getStringExtra(EXTRA_API_KEY).orEmpty().trim()
                val origin = LatLon(
                    intent.getDoubleExtra(EXTRA_ORIGIN_LAT, 47.3769),
                    intent.getDoubleExtra(EXTRA_ORIGIN_LON, 8.5417),
                )
                val destination = LatLon(
                    intent.getDoubleExtra(EXTRA_DEST_LAT, 47.3869),
                    intent.getDoubleExtra(EXTRA_DEST_LON, 8.5552),
                )
                if (!enterForeground("Running offline demo")) return START_NOT_STICKY
                ensureConnected()
                basemapGen.incrementAndGet()
                ble?.dropPendingBasemap()
                pendingShare = null
                pendingMirrorTurn = null
                lastMirrorTurn = null
                pendingDemo = Triple(apiKey, origin, destination)
                offline = if (apiKey.isEmpty()) OfflineProvider(origin, destination) else null
                setMode(Mode.DEMO, "Offline demo ready")
                if (helloAccepted && ble?.state == TpathBleClient.LinkState.CONNECTED) {
                    val toRun = pendingDemo
                    pendingDemo = null
                    if (toRun != null) {
                        sendSessionSetup(offrouteM = 60)
                        routeWorker.execute { planAndSendDemo(toRun.first, toRun.second, toRun.third) }
                    }
                }
            }

            else -> {
                if (!isRunning) stopSelf()
            }
        }
        return START_NOT_STICKY
    }

    override fun onDestroy() {
        stopEverything()
        super.onDestroy()
    }

    // ------------------------------------------------------------- lifecycle

    private fun enterForeground(text: String): Boolean {
        val fine = checkSelfPermission(Manifest.permission.ACCESS_FINE_LOCATION) == PackageManager.PERMISSION_GRANTED
        val coarse = checkSelfPermission(Manifest.permission.ACCESS_COARSE_LOCATION) == PackageManager.PERMISSION_GRANTED
        if (!fine && !coarse) {
            report("Location permission is required to start the bridge")
            stopSelf()
            return false
        }
        val notification = buildNotification(text)
        return try {
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
                startForeground(
                    NOTIFICATION_ID,
                    notification,
                    ServiceInfo.FOREGROUND_SERVICE_TYPE_LOCATION,
                )
            } else {
                startForeground(NOTIFICATION_ID, notification)
            }
            true
        } catch (error: SecurityException) {
            report("Foreground service denied: ${error.message}")
            stopSelf()
            false
        }
    }

    private fun ensureConnected() {
        if (routeWorker.isShutdown) {
            routeWorker = Executors.newSingleThreadExecutor()
        }
        if (basemapWorker.isShutdown) {
            basemapWorker = Executors.newSingleThreadExecutor()
        }
        if (locations == null) {
            val provider = LocationProvider(
                this,
                onFix = { fix -> onFix(fix) },
                onHeadingChanged = { azDeg -> onHeadingChanged(azDeg) },
            )
            locations = provider
            provider.start()
        }
        if (ble != null) {
            if (ble?.state == TpathBleClient.LinkState.DISCONNECTED ||
                ble?.state == TpathBleClient.LinkState.ERROR
            ) {
                ble?.startScan()
            }
            return
        }

        val client = TpathBleClient(this, object : TpathBleClient.Listener {
            override fun onFrame(frame: TpathCodec.Frame) {
                when (frame.type) {
                    Tpath.MSG_HELLO_ACK -> {
                        val ack = TpathCodec.parseHelloAck(frame)
                        helloAccepted = ack != null && ack.accepted == 1
                        report(
                            if (helloAccepted) {
                                "Handshake accepted (MTU ${ack?.attMtu})"
                            } else {
                                "Handshake rejected"
                            },
                        )
                        if (helloAccepted) {
                            dispatchPendingAfterHandshake()
                        }
                    }

                    Tpath.MSG_ROUTE_READY -> {
                        val ready = TpathCodec.parseRouteReady(frame)
                        report("Watch decoded route (${ready?.decodedPoints} pts)")
                    }

                    Tpath.MSG_BASEMAP_READY -> {
                        val ready = TpathCodec.parseBasemapReady(frame)
                        report(
                            if (ready?.crcOk == 1) {
                                "Watch decoded basemap"
                            } else {
                                "Watch rejected basemap (CRC mismatch)"
                            },
                        )
                    }

                    Tpath.MSG_STATE -> {
                        val state = TpathCodec.parseState(frame)
                        val name = stateName(state?.state ?: 0)
                        if (name != watchStateText) {
                            watchStateText = name
                            report("Watch is $name")
                        }
                    }

                    Tpath.MSG_ERROR -> {
                        val error = TpathCodec.parseError(frame)
                        report("Watch error ${error?.code}: ${error?.text.orEmpty()}")
                    }

                    else -> Unit
                }
            }

            override fun onLinkState(state: TpathBleClient.LinkState, detail: String) {
                handler.removeCallbacks(reconnectRunnable)
                val suffix = if (detail.isNotEmpty()) " ($detail)" else ""
                updateStatus(
                    running = true,
                    mode = mode,
                    linkState = state,
                    watchState = watchStateText,
                    activeSummary = activeSummary,
                    logLine = "Link: $state$suffix",
                )
                Log.i(TAG, "Link: $state$suffix")
                when (state) {
                    TpathBleClient.LinkState.CONNECTED -> {
                        helloAccepted = false
                        sendHello()
                    }
                    TpathBleClient.LinkState.DISCONNECTED -> {
                        helloAccepted = false
                        watchStateText = "offline"
                        if (isRunning) {
                            handler.postDelayed(reconnectRunnable, RECONNECT_DELAY_MS)
                        }
                    }
                    else -> Unit
                }
            }

            override fun onRequest(code: Int, value: Int) {
                if (code == 0x03 || code == 0x04) {
                    if (value in 13..18) {
                        requestedZoom = value
                        report("Watch requested zoom $requestedZoom")
                    } else {
                        report(if (code == 0x04) "Watch requested recenter" else "Watch requested reroute")
                    }
                    val pos = locations?.bestKnownLocation()
                    if (pos != null && (mode == Mode.MIRROR || mode == Mode.SHARED_ROUTE)) {
                        basemapGen.incrementAndGet()
                        ble?.dropPendingBasemap()
                        refreshOsmBasemapAsync(pos, zoom = requestedZoom, allowFallback = (mode == Mode.MIRROR))
                    }
                }
            }
        })
        ble = client
        isRunning = true
        client.startScan()
    }

    private val reconnectRunnable = Runnable {
        if (isRunning && ble?.state != TpathBleClient.LinkState.CONNECTED) {
            report("Reconnecting to watch...")
            ble?.startScan()
        }
    }

    private fun stopEverything() {
        handler.removeCallbacks(reconnectRunnable)
        stopDemoTicker()
        locations?.stop()
        locations = null
        ble?.close()
        ble = null
        offline = null
        route = null
        activeBasemapBounds = null
        pendingDemo = null
        pendingShare = null
        pendingMirrorTurn = null
        lastMirrorTurn = null
        helloAccepted = false
        mode = Mode.IDLE
        watchStateText = "offline"
        activeSummary = "Not connected"
        routeWorker.shutdownNow()
        basemapWorker.shutdownNow()
        osmBasemap.shutdown()
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.N) {
            stopForeground(STOP_FOREGROUND_REMOVE)
        } else {
            @Suppress("DEPRECATION")
            stopForeground(true)
        }
        updateStatus(
            running = false,
            mode = Mode.IDLE,
            linkState = TpathBleClient.LinkState.IDLE,
            watchState = "offline",
            activeSummary = "Not connected",
            logLine = "Bridge stopped",
        )
    }

    private fun dispatchPendingAfterHandshake() {
        val share = pendingShare
        if (share != null) {
            pendingShare = null
            sendSessionSetup(offrouteM = 60)
            routeWorker.execute { runSharedRoute(share) }
            return
        }
        val demo = pendingDemo
        if (demo != null) {
            pendingDemo = null
            sendSessionSetup(offrouteM = 60)
            routeWorker.execute { planAndSendDemo(demo.first, demo.second, demo.third) }
            return
        }
        val turn = pendingMirrorTurn
        if (turn != null) {
            pendingMirrorTurn = null
            sendSessionSetup(offrouteM = 5000)
            routeWorker.execute { pushMirrorTurn(turn, force = true) }
            return
        }
        sendSessionSetup(offrouteM = 60)
    }

    private fun clearActiveRoute(nextMode: Mode, summary: String) {
        stopDemoTicker()
        offline = null
        route = null
        pendingShare = null
        pendingDemo = null
        pendingMirrorTurn = null
        lastMirrorTurn = null
        activeBasemapBounds = null
        isLongOsmRoute = false
        hazards.reset()
        sendRouteClear()
        setMode(nextMode, summary)
        updateNotification(summary)
        report(summary)
    }

    private fun setMode(nextMode: Mode, summary: String) {
        mode = nextMode
        activeSummary = summary
        updateStatus(
            running = true,
            mode = nextMode,
            linkState = ble?.state ?: TpathBleClient.LinkState.IDLE,
            watchState = watchStateText,
            activeSummary = summary,
        )
    }

    // ------------------------------------------------------------- protocol

    private fun sendHello() {
        val caps = Tpath.PHONE_CAP_STATIC_MAPS or
            Tpath.PHONE_CAP_ROUTES_API or
            Tpath.PHONE_CAP_OSRM_FALLBACK
        val tzMin = TimeZone.getDefault().getOffset(System.currentTimeMillis()) / 60_000
        val sign = if (tzMin >= 0) "+" else ""
        val model = (Build.MODEL ?: "phone").take(14)
        val frame = TpathCodec.hello(
            appVersion = 0x0201,
            phoneCaps = caps,
            watchCaps = 0,
            name = "$model|TZ$sign$tzMin",
        )
        ble?.send(frame)
    }

    private fun sendSessionSetup(offrouteM: Int) {
        ble?.send(TpathCodec.setOptions(0x001F, offrouteM, 30))
        ble?.send(TpathCodec.setView(Tpath.VIEW_FOLLOW, 15, 12))
    }

    private fun sendRouteClear() {
        if (ble?.state == TpathBleClient.LinkState.CONNECTED) {
            ble?.send(TpathCodec.routeClear())
        }
    }

    // -------------------------------------------------------- Option A mirror

    private fun readMirrorTurn(intent: Intent): MirroredTurn? {
        val pkg = intent.getStringExtra(EXTRA_MIRROR_PKG) ?: return null
        val maneuver = intent.getIntExtra(EXTRA_MIRROR_MANEUVER, Tpath.MAN_STRAIGHT)
        val distanceM = intent.getIntExtra(EXTRA_MIRROR_DIST_M, 0)
        val street = intent.getStringExtra(EXTRA_MIRROR_STREET).orEmpty().ifEmpty { "Continue" }
        val rem = if (intent.hasExtra(EXTRA_MIRROR_REM_M)) intent.getIntExtra(EXTRA_MIRROR_REM_M, 0) else null
        val eta = if (intent.hasExtra(EXTRA_MIRROR_ETA_S)) intent.getIntExtra(EXTRA_MIRROR_ETA_S, 0) else null
        val thenMan = if (intent.hasExtra(EXTRA_MIRROR_THEN_MANEUVER)) {
            intent.getIntExtra(EXTRA_MIRROR_THEN_MANEUVER, Tpath.MAN_UNKNOWN).takeIf { it != Tpath.MAN_UNKNOWN }
        } else {
            null
        }
        return MirroredTurn(pkg, maneuver, distanceM, street, rem, eta, thenMan)
    }

    private fun handleMirrorUpdate(turn: MirroredTurn) {
        val enteringMirror = mode != Mode.MIRROR
        setMode(Mode.MIRROR, "${turn.distanceM} m · ${turn.street}")
        updateNotification("${turn.distanceM} m · ${turn.street}")

        if (!helloAccepted || ble?.state != TpathBleClient.LinkState.CONNECTED) {
            pendingMirrorTurn = turn
            return
        }
        if (enteringMirror) {
            sendSessionSetup(offrouteM = 5000)
        }
        routeWorker.execute { pushMirrorTurn(turn, force = enteringMirror) }
    }

    private fun pushMirrorTurn(turn: MirroredTurn, force: Boolean) {
        val now = System.currentTimeMillis()
        if (!force && !MirrorRouteBuilder.shouldRepublish(lastMirrorTurn, turn, lastMirrorAtMs, now)) {
            return
        }
        val anchor = locations?.bestKnownLocation() ?: LatLon(0.0, 0.0)
        val rId = routeId++
        val built = MirrorRouteBuilder.build(turn, anchor, lastBearingDeg.toDouble(), rId)
        route = built
        lastMirrorTurn = turn
        lastMirrorAtMs = now
        sendRoute(built)

        val validAnchor = anchor.latitude != 0.0 || anchor.longitude != 0.0
        val needBasemap = validAnchor && (
            force ||
                activeBasemapBounds == null ||
                (isMapNearEdge(anchor) && (now - lastBasemapAtMs >= BASEMAP_REFRESH_FLOOR_MS))
            )
        if (needBasemap) {
            refreshOsmBasemapAsync(anchor, zoom = requestedZoom, allowFallback = true)
        }
        report("Mirror: ${turn.distanceM} m · ${turn.street}")
    }

    // -------------------------------------------------------- Option B share

    private fun runSharedRoute(req: SharedRequest) {
        try {
            val parsed = ShareDestinationParser.parse(req.text, req.subject, req.uri)
            if (parsed == null) {
                report("Could not read a destination from the shared content")
                setMode(Mode.BRIDGE, "Share unreadable — standby")
                return
            }
            val resolved = DestinationResolver(this).resolve(parsed)
            if (resolved == null) {
                report("Could not resolve destination coordinates")
                setMode(Mode.BRIDGE, "Destination lookup failed")
                return
            }
            setMode(Mode.SHARED_ROUTE, "Routing to ${resolved.label}...")
            updateNotification("Routing to ${resolved.label}")

            var origin = locations?.bestKnownLocation()
            if (origin == null) {
                repeat(12) {
                    if (origin != null) return@repeat
                    Thread.sleep(500L)
                    origin = locations?.bestKnownLocation()
                }
            }
            val start = origin
            if (start == null) {
                report("No GPS fix available to plan the route")
                setMode(Mode.BRIDGE, "Waiting for GPS fix")
                return
            }

            val useGoogle = req.apiKey.isNotEmpty()
            val planned = if (useGoogle) {
                GoogleRoutesClient(req.apiKey).fetchRoute(start, resolved.location)
                    .copy(routeId = routeId++)
            } else {
                OsrmRoutesClient().fetchRoute(start, resolved.location, routeId++)
            }

            val basemap = try {
                if (useGoogle) {
                    GoogleStaticMapsClient(req.apiKey).fetchBasemap(planned)
                } else {
                    osmBasemap.fetchForRoute(planned, start, mapId++)
                        ?: osmBasemap.renderFallbackAround(start, mapId++)
                }
            } catch (error: Exception) {
                Log.w(TAG, "basemap fetch failed: ${error.message}")
                null
            }

            val finalRoute = if (basemap == null) {
                planned.copy(geometryOnly = true, noBasemap = true)
            } else {
                planned
            }
            route = finalRoute
            isLongOsmRoute = !useGoogle &&
                OfflineRoute.haversineM(finalRoute.south, finalRoute.west, finalRoute.north, finalRoute.east) > 2500.0
            activeBasemapBounds = basemap?.let { doubleArrayOf(it.south, it.west, it.north, it.east) }
            lastBasemapAtMs = System.currentTimeMillis()

            sendRoute(finalRoute)
            if (basemap != null) {
                sendBasemap(basemap)
            }
            val km = "%.1f km".format(finalRoute.distanceM / 1000.0)
            val summary = "${resolved.label} · $km"
            setMode(Mode.SHARED_ROUTE, summary)
            updateNotification(summary)
            report("Shared route sent: $summary (${if (useGoogle) "Google" else "OSRM + OSM"})")
        } catch (error: Exception) {
            Log.w(TAG, "shared route failed: ${error.message}")
            report("Shared route failed: ${error.message}")
            setMode(Mode.BRIDGE, "Route error — standby")
        }
    }

    // -------------------------------------------------------- Offline demo

    private fun planAndSendDemo(apiKey: String, origin: LatLon, destination: LatLon) {
        try {
            val provider = offline
            val planned = if (provider != null) {
                provider.route.copy(routeId = routeId++)
            } else {
                GoogleRoutesClient(apiKey).fetchRoute(origin, destination).copy(routeId = routeId++)
            }
            val basemap = try {
                if (provider != null) {
                    provider.basemap()?.copy(mapId = mapId++)
                } else {
                    GoogleStaticMapsClient(apiKey).fetchBasemap(planned)?.copy(mapId = mapId++)
                }
            } catch (error: Exception) {
                Log.w(TAG, "demo basemap failed: ${error.message}")
                null
            }
            val finalRoute = if (basemap == null) {
                planned.copy(geometryOnly = true, noBasemap = true)
            } else {
                planned
            }
            route = finalRoute
            activeBasemapBounds = basemap?.let { doubleArrayOf(it.south, it.west, it.north, it.east) }
            lastBasemapAtMs = System.currentTimeMillis()
            sendRoute(finalRoute)
            if (basemap != null) {
                sendBasemap(basemap)
            }
            setMode(Mode.DEMO, "Offline demo active")
            report("Demo route ready: ${finalRoute.distanceM} m, ${finalRoute.steps.size} steps")
            if (provider != null) {
                startSyntheticFixes(provider)
            }
        } catch (error: Exception) {
            report("Demo route failed: ${error.message}")
        }
    }

    // -------------------------------------------------------- basemap helper

    private fun isMapNearEdge(pos: LatLon): Boolean {
        val b = activeBasemapBounds ?: return true
        return WebMercatorMath.isNearEdge(pos.latitude, pos.longitude, b[0], b[1], b[2], b[3])
    }

    private fun refreshOsmBasemapAsync(center: LatLon, zoom: Int, allowFallback: Boolean) {
        if (basemapWorker.isShutdown) return
        val myGen = basemapGen.get()
        basemapRefreshing = true
        basemapWorker.execute {
            try {
                if (basemapGen.get() != myGen) return@execute
                fetchAndSendOsmBasemap(center, zoom, allowFallback, myGen)
            } finally {
                basemapRefreshing = false
            }
        }
    }

    private fun fetchAndSendOsmBasemap(center: LatLon, zoom: Int, allowFallback: Boolean, expectedGen: Int) {
        val basemap: Basemap = osmBasemap.fetchAround(center, mapId++, zoom)
            ?: (if (allowFallback) osmBasemap.renderFallbackAround(center, mapId++) else null)
            ?: return
        if (basemapGen.get() != expectedGen) return
        activeBasemapBounds = doubleArrayOf(basemap.south, basemap.west, basemap.north, basemap.east)
        lastBasemapAtMs = System.currentTimeMillis()
        sendBasemap(basemap)
    }

    // -------------------------------------------------------- frame senders

    private fun sendRoute(route: Route) {
        val client = ble ?: return
        if (!client.mtuFitsChunks) {
            report("ATT MTU ${client.attMtu} is too small (need 515)")
            return
        }
        var flags = Tpath.ROUTE_FLAG_HAS_STEPS
        if (route.geometryOnly) flags = flags or Tpath.ROUTE_FLAG_GEOMETRY_ONLY
        if (route.noBasemap) flags = flags or Tpath.ROUTE_FLAG_NO_BASEMAP

        val polylineBytes = route.polyline.toByteArray(Charsets.UTF_8)
        client.send(
            TpathCodec.routeMeta(
                routeId = route.routeId,
                polylineLen = polylineBytes.size,
                pointCount = route.pointCount,
                distanceM = route.distanceM,
                durationS = route.durationS,
                stepCount = route.steps.size,
                southE7 = (route.south * 1e7).toInt(),
                westE7 = (route.west * 1e7).toInt(),
                northE7 = (route.north * 1e7).toInt(),
                eastE7 = (route.east * 1e7).toInt(),
                zoomHint = 15,
                flags = flags,
            ),
        )

        val chunks = polylineBytes.toList().chunked(Tpath.MAX_CHUNK_PAYLOAD)
            .ifEmpty { listOf(emptyList()) }
        chunks.forEachIndexed { index, chunk ->
            client.send(TpathCodec.polylineChunk(index, chunks.size, chunk.toByteArray()))
        }

        for (step in route.steps) {
            client.send(
                TpathCodec.step(
                    index = step.index,
                    maneuver = step.maneuver,
                    latE7 = (step.latitude * 1e7).toInt(),
                    lonE7 = (step.longitude * 1e7).toInt(),
                    text = step.text,
                ),
            )
        }
        hazards.reset()
    }

    private fun sendBasemap(basemap: Basemap) {
        val client = ble ?: return
        val crc = TpathCodec.crc16(basemap.jpeg)
        client.send(
            TpathCodec.basemapBegin(
                mapId = basemap.mapId,
                jpegLen = basemap.jpeg.size,
                width = basemap.width,
                height = basemap.height,
                crc = crc,
                zoom = 15,
                format = 1,
                southE7 = (basemap.south * 1e7).toInt(),
                westE7 = (basemap.west * 1e7).toInt(),
                northE7 = (basemap.north * 1e7).toInt(),
                eastE7 = (basemap.east * 1e7).toInt(),
            ),
        )
        val chunks = basemap.jpeg.toList().chunked(Tpath.MAX_CHUNK_PAYLOAD)
        chunks.forEachIndexed { index, chunk ->
            client.send(TpathCodec.basemapChunk(index, chunks.size, chunk.toByteArray()))
        }
        client.send(TpathCodec.basemapEnd(basemap.mapId, crc))
    }

    // --------------------------------------------------------------- fixes

    private fun onHeadingChanged(azimuthDeg: Float) {
        lastBearingDeg = azimuthDeg
        if (mode == Mode.DEMO && offline != null) return
        val client = ble ?: return
        if (client.state != TpathBleClient.LinkState.CONNECTED || !helloAccepted) return
        val now = System.currentTimeMillis()
        if (now - lastHeadingFixAt < 250L || client.outboxSize > 4) return
        lastHeadingFixAt = now
        val pos = locations?.bestKnownLocation() ?: LatLon(0.0, 0.0)
        val liveSpeed = locations?.lastFix?.speedCms ?: 0
        val flags = Tpath.FIX_VALID or Tpath.FIX_HAS_BEARING
        client.sendUrgent(
            TpathCodec.fix(
                latE7 = (pos.latitude * 1e7).toInt(),
                lonE7 = (pos.longitude * 1e7).toInt(),
                speedCms = liveSpeed,
                bearingDegX10 = ((azimuthDeg.toInt() * 10) % 3600 + 3600) % 3600,
                accuracyCm = 1000,
                unixTime = (now / 1000L and 0xFFFFFFFFL).toInt(),
                satellites = 0,
                flags = flags,
            ),
        )
    }

    private fun onFix(fix: Fix) {
        lastBearingDeg = fix.bearingDeg
        if (mode == Mode.DEMO && offline != null) {
            return
        }
        sendFix(
            fix.latitude,
            fix.longitude,
            fix.speedCms,
            fix.bearingDeg,
            fix.accuracyCm,
            fix.satellites,
        )
        val now = System.currentTimeMillis()
        val pos = LatLon(fix.latitude, fix.longitude)
        if ((mode == Mode.MIRROR || (mode == Mode.SHARED_ROUTE && isLongOsmRoute)) &&
            helloAccepted &&
            isMapNearEdge(pos) &&
            now - lastBasemapAtMs >= BASEMAP_REFRESH_FLOOR_MS
        ) {
            refreshOsmBasemapAsync(pos, zoom = requestedZoom, allowFallback = mode == Mode.MIRROR)
        }
    }

    private fun sendFix(
        latitude: Double,
        longitude: Double,
        speedCms: Int,
        bearingDeg: Float,
        accuracyCm: Int,
        satellites: Int,
    ) {
        val client = ble ?: return
        if (client.state != TpathBleClient.LinkState.CONNECTED || !helloAccepted) {
            return
        }
        val now = System.currentTimeMillis()
        if (now - lastFixAt < FIX_INTERVAL_MS) {
            return
        }
        // Avoid piling redundant fixes behind a large basemap transfer.
        if (client.outboxSize > MAX_FIX_OUTBOX) {
            return
        }
        lastFixAt = now
        val flags = Tpath.FIX_VALID or Tpath.FIX_HAS_BEARING or Tpath.FIX_IS_MOVING
        client.sendUrgent(
            TpathCodec.fix(
                latE7 = (latitude * 1e7).toInt(),
                lonE7 = (longitude * 1e7).toInt(),
                speedCms = speedCms,
                bearingDegX10 = ((bearingDeg.toInt() * 10) % 3600 + 3600) % 3600,
                accuracyCm = accuracyCm,
                unixTime = (now / 1000L and 0xFFFFFFFFL).toInt(),
                satellites = satellites,
                flags = flags,
            ),
        )

        if (mode == Mode.SHARED_ROUTE || mode == Mode.DEMO) {
            val hazard = hazards.update(
                nowMs = now,
                latitude = latitude,
                longitude = longitude,
                bearingDeg = bearingDeg.toDouble(),
                routePolyline = route?.polyline,
            )
            if (hazard != null) {
                client.send(hazard)
            }
            if (!routeWorker.isShutdown) {
                if (hazards.needsCountry(now, latitude, longitude)) {
                    routeWorker.execute { resolveCountry(latitude, longitude) }
                }
                if (hazards.needsRefresh(now, latitude, longitude)) {
                    routeWorker.execute { hazards.refresh(latitude, longitude) }
                }
            }
        }
    }

    private fun resolveCountry(latitude: Double, longitude: Double) {
        val code = hazards.resolveCountry(countries, latitude, longitude)
        val where = if (code != null) "in $code" else "with an unknown country"
        report("Speed-camera alerts ${if (hazards.alertsEnabled()) "on" else "off"} $where")
    }

    private fun startSyntheticFixes(provider: OfflineProvider) {
        stopDemoTicker()
        syntheticAlong = 0.0
        fixTicker.provider = provider
        handler.post(fixTicker)
    }

    private fun stopDemoTicker() {
        handler.removeCallbacks(fixTicker)
        fixTicker.provider = null
    }

    private val fixTicker = object : Runnable {
        var provider: OfflineProvider? = null

        override fun run() {
            val source = provider
            if (source != null && ble?.state == TpathBleClient.LinkState.CONNECTED) {
                val position = source.pointAt(syntheticAlong)
                sendFix(position.latitude, position.longitude, 1200, position.bearingDeg, 800, 9)
                syntheticAlong = (syntheticAlong + 12.0) % source.lengthM
            }
            handler.postDelayed(this, FIX_INTERVAL_MS)
        }
    }

    // -------------------------------------------------------- notifications

    private fun createNotificationChannel() {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.O) return
        val manager = getSystemService(NotificationManager::class.java)
        val channel = NotificationChannel(
            CHANNEL_ID,
            "Wayfinder Bridge",
            NotificationManager.IMPORTANCE_LOW,
        ).apply {
            description = "Keeps the M5Stack StopWatch link alive"
            setShowBadge(false)
        }
        manager.createNotificationChannel(channel)
    }

    private fun updateNotification(text: String) {
        val manager = getSystemService(NotificationManager::class.java) ?: return
        manager.notify(NOTIFICATION_ID, buildNotification(text))
    }

    private fun buildNotification(text: String): Notification {
        val intent = Intent(this, MainActivity::class.java)
        val pending = PendingIntent.getActivity(
            this,
            0,
            intent,
            PendingIntent.FLAG_UPDATE_CURRENT or PendingIntent.FLAG_IMMUTABLE,
        )
        val builder = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) {
            Notification.Builder(this, CHANNEL_ID)
        } else {
            @Suppress("DEPRECATION")
            Notification.Builder(this)
        }
        return builder
            .setContentTitle("Wayfinder Bridge")
            .setContentText(text)
            .setSmallIcon(android.R.drawable.ic_menu_mylocation)
            .setContentIntent(pending)
            .setOngoing(true)
            .build()
    }

    private fun report(message: String) {
        Log.i(TAG, message)
        updateStatus(
            running = isRunning,
            mode = mode,
            linkState = ble?.state ?: TpathBleClient.LinkState.IDLE,
            watchState = watchStateText,
            activeSummary = activeSummary,
            logLine = message,
        )
    }

    private fun stateName(state: Int): String = when (state) {
        0 -> "booting"
        1 -> "idle"
        2 -> "connecting"
        3 -> "handshaking"
        4 -> "route ready"
        5 -> "loading map"
        6 -> "navigating"
        7 -> "degraded"
        8 -> "sleeping"
        9 -> "in error"
        else -> "unknown"
    }
}
