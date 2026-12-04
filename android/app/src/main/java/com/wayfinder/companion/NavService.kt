package com.wayfinder.companion

import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.PendingIntent
import android.app.Service
import android.content.Context
import android.content.Intent
import android.content.pm.ServiceInfo
import android.os.Build
import android.os.Handler
import android.os.IBinder
import android.os.Looper
import android.util.Log
import com.wayfinder.companion.ble.TpathBleClient
import com.wayfinder.companion.data.AndroidHazardLog
import com.wayfinder.companion.data.CountryPolicy
import com.wayfinder.companion.data.GeocoderCountryResolver
import com.wayfinder.companion.data.GoogleRoutesClient
import com.wayfinder.companion.data.GoogleStaticMapsClient
import com.wayfinder.companion.data.HazardTracker
import com.wayfinder.companion.data.LocationProvider
import com.wayfinder.companion.data.OfflineProvider
import com.wayfinder.companion.data.OsmSpeedCameraClient
import com.wayfinder.companion.model.Fix
import com.wayfinder.companion.model.LatLon
import com.wayfinder.companion.model.Route
import com.wayfinder.tpath.Tpath
import com.wayfinder.tpath.TpathCodec
import java.util.concurrent.ExecutorService
import java.util.concurrent.Executors

/**
 * The navigation service.
 *
 * It owns the BLE link, the location source and the route planner, and it
 * runs as a foreground service so the fixes keep flowing while the screen is
 * off. The Google API key is read from the app's private preferences: it
 * never leaves the phone and is never sent to the watch.
 */
class NavService : Service() {

    companion object {
        private const val TAG = "NavService"
        const val CHANNEL_ID = "trip_path_navigation"
        const val NOTIFICATION_ID = 1

        const val ACTION_START = "com.wayfinder.companion.START"
        const val ACTION_STOP = "com.wayfinder.companion.STOP"

        const val EXTRA_API_KEY = "api_key"
        const val EXTRA_ORIGIN_LAT = "origin_lat"
        const val EXTRA_ORIGIN_LON = "origin_lon"
        const val EXTRA_DEST_LAT = "dest_lat"
        const val EXTRA_DEST_LON = "dest_lon"

        /** How often the phone pushes a fix, in milliseconds. */
        const val FIX_INTERVAL_MS = 1000L
    }

    /** Reported to the activity so the user can see what is happening. */
    interface Listener {
        fun onServiceEvent(message: String)
    }

    private var worker: ExecutorService = Executors.newSingleThreadExecutor()
    private val handler = Handler(Looper.getMainLooper())

    private var ble: TpathBleClient? = null
    private var locations: LocationProvider? = null
    private var route: Route? = null
    private var routeId = 1
    private var lastFixAt = 0L
    private var helloAccepted = false
    private var listener: Listener? = null

    /**
     * Speed cameras ahead on the route. The selection is pure, so it runs on
     * the thread that delivers the fix; the Overpass fetch that fills its
     * cache and the country lookup that decides whether the country alerts at
     * all are posted to [worker].
     */
    private val hazards = HazardTracker(
        source = OsmSpeedCameraClient(),
        policy = CountryPolicy(),
        log = AndroidHazardLog("HazardTracker"),
    )

    /**
     * The country for the hazard policy: no key, no account, no permission.
     *
     * Lazy because a Service's fields are initialised before the framework
     * attaches its context, so there is nothing to hand a geocoder yet.
     */
    private val countries by lazy { GeocoderCountryResolver(applicationContext) }

    /**
     * Set when the session runs without a Google API key: the route, the
     * basemap and the position are then all produced on the phone.
     */
    private var offline: OfflineProvider? = null
    private var online = false

    /** How far along the route the simulated position has walked, in metres. */
    private var syntheticAlong = 0.0

    override fun onCreate() {
        super.onCreate()
        createNotificationChannel()
    }

    override fun onBind(intent: Intent?): IBinder? = null

    override fun onStartCommand(intent: Intent?, flags: Int, startId: Int): Int {
        // A system restart delivers a null intent. The session state lives
        // only in the extras, so there is nothing to resume: without this the
        // `when` matched nothing, startForeground() was never called, and
        // Android killed the process for not going to the foreground in time.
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

            ACTION_START -> {
                val apiKey = intent.getStringExtra(EXTRA_API_KEY).orEmpty()
                val origin = LatLon(
                    intent.getDoubleExtra(EXTRA_ORIGIN_LAT, 0.0),
                    intent.getDoubleExtra(EXTRA_ORIGIN_LON, 0.0),
                )
                val destination = LatLon(
                    intent.getDoubleExtra(EXTRA_DEST_LAT, 0.0),
                    intent.getDoubleExtra(EXTRA_DEST_LON, 0.0),
                )
                startNavigation(apiKey, origin, destination)
            }

            else -> {
                stopSelf()
                return START_NOT_STICKY
            }
        }
        // The session cannot be rebuilt from a null intent, so asking the
        // system to restart it would only produce the case handled above.
        return START_NOT_STICKY
    }

    override fun onDestroy() {
        stopEverything()
        super.onDestroy()
    }

    // ------------------------------------------------------------- session

    private fun startNavigation(apiKey: String, origin: LatLon, destination: LatLon) {
        startForeground(NOTIFICATION_ID, buildNotification("Connecting to the watch"))

        // The service can be stopped and started again; the old executor is
        // dead by then, and a session without it would never plan a route.
        if (worker.isShutdown) {
            worker = Executors.newSingleThreadExecutor()
        }

        // Without an API key the session runs entirely on the phone: the
        // route, the basemap and the position are all generated here.
        online = apiKey.isNotEmpty()
        offline = if (online) null else OfflineProvider(origin, destination)
        if (!online) {
            report("No Google API key: the route, the basemap and the position are generated on the phone")
        }

        val client = TpathBleClient(this, object : TpathBleClient.Listener {
            override fun onFrame(frame: TpathCodec.Frame) {
                when (frame.type) {
                    Tpath.MSG_HELLO_ACK -> {
                        val ack = TpathCodec.parseHelloAck(frame)
                        helloAccepted = ack != null && ack.accepted == 1
                        report(
                            if (helloAccepted) {
                                "The watch accepted the handshake (MTU ${ack?.attMtu})"
                            } else {
                                "The watch rejected the handshake"
                            },
                        )
                        if (helloAccepted) {
                            // The route and the basemap go out only now: the
                            // watch drops anything that arrives before the
                            // handshake, and the link is only up now.
                            sendSessionSetup()
                            worker.execute { planAndSend(apiKey, origin, destination) }
                        }
                    }

                    Tpath.MSG_ROUTE_READY -> {
                        val ready = TpathCodec.parseRouteReady(frame)
                        report("The watch decoded the route (${ready?.decodedPoints} points)")
                    }

                    Tpath.MSG_BASEMAP_READY -> {
                        val ready = TpathCodec.parseBasemapReady(frame)
                        report(
                            if (ready?.crcOk == 1) {
                                "The watch decoded the basemap"
                            } else {
                                "The watch rejected the basemap (CRC mismatch)"
                            },
                        )
                    }

                    Tpath.MSG_STATE -> {
                        val state = TpathCodec.parseState(frame)
                        report("The watch is ${stateName(state?.state ?: 0)}")
                    }

                    Tpath.MSG_ERROR -> {
                        val error = TpathCodec.parseError(frame)
                        report("The watch reported error ${error?.code}")
                    }

                    else -> Unit
                }
            }

            override fun onLinkState(state: TpathBleClient.LinkState, detail: String) {
                report("The link is $state $detail")
                if (state == TpathBleClient.LinkState.CONNECTED) {
                    sendHello()
                    // Only a real route can use the phone's GNSS. With a
                    // generated route the position is walked along the route
                    // instead, so the driver stays on it.
                    if (online) {
                        locations?.start()
                    }
                }
            }

            override fun onRequest(code: Int, value: Int) {
                if (code == 0x03) {
                    // REROUTE
                    report("The watch asked for a new route")
                    worker.execute { planAndSend(apiKey, origin, destination) }
                } else if (code == 0x04) {
                    // RECENTER
                    report("The watch asked to be re-centred")
                    worker.execute { planAndSend(apiKey, origin, destination) }
                }
            }
        })
        ble = client
        client.startScan()

        val provider = LocationProvider(this) { fix -> onFix(fix) }
        locations = provider
        // In the offline mode the route is generated on the phone, so the
        // real position belongs to a different route entirely: it would put
        // the driver off the route and the watch would go degraded.
        if (online) {
            provider.start()
        }
    }

    private fun stopEverything() {
        handler.removeCallbacks(fixTicker)
        fixTicker.provider = null
        locations?.stop()
        locations = null
        ble?.close()
        ble = null
        offline = null
        worker.shutdownNow()
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.N) {
            stopForeground(STOP_FOREGROUND_REMOVE)
        } else {
            @Suppress("DEPRECATION")
            stopForeground(true)
        }
    }

    private fun sendHello() {
        val caps = Tpath.PHONE_CAP_STATIC_MAPS or Tpath.PHONE_CAP_ROUTES_API
        val frame = TpathCodec.hello(
            appVersion = 0x0100,
            phoneCaps = caps,
            watchCaps = 0,
            name = android.os.Build.MODEL ?: "phone",
        )
        ble?.send(frame)
    }

    /**
     * How the watch should behave: metric units, voice, an automatic basemap
     * refresh, haptics and off-route alerts, in the follow view.
     *
     * This is the same setup the desktop harness sends, so the watch is in the
     * same state in both runs.
     */
    private fun sendSessionSetup() {
        ble?.send(TpathCodec.setOptions(0x001F, 60, 30))
        ble?.send(TpathCodec.setView(Tpath.VIEW_FOLLOW, 15, 12))
    }

    // ---------------------------------------------------------- route plan

    private fun planAndSend(apiKey: String, origin: LatLon, destination: LatLon) {
        try {
            val provider = offline
            val planned = if (provider != null) {
                provider.route
            } else {
                GoogleRoutesClient(apiKey).fetchRoute(origin, destination)
            }

            // Fetch the basemap before announcing the route. The watch only
            // draws the polyline itself when ROUTE_META says so, and the flags
            // travel in that frame: telling it after the fact left the panel
            // empty whenever the map could not be fetched.
            val basemap = try {
                if (provider != null) {
                    provider.basemap()
                } else {
                    GoogleStaticMapsClient(apiKey).fetchBasemap(planned)
                }
            } catch (error: Exception) {
                Log.w(TAG, "the basemap request failed: ${error.message}")
                null
            }

            val newRoute = if (basemap == null) {
                planned.copy(geometryOnly = true, noBasemap = true)
            } else {
                planned
            }
            route = newRoute
            sendRoute(newRoute)
            report("Route ready: ${newRoute.distanceM} m, ${newRoute.steps.size} steps")

            if (basemap != null) {
                sendBasemap(basemap)
                report("Basemap sent (${basemap.jpeg.size} bytes)")
            } else {
                report("No basemap: the watch will draw the route itself")
            }

            // The watch has no GNSS receiver: with a generated route the
            // position has to come from somewhere, and the only sensible
            // place is the route itself.
            if (provider != null) {
                startSyntheticFixes(provider)
            }
        } catch (error: Exception) {
            Log.w(TAG, "the route request failed: ${error.message}")
            report("The route request failed: ${error.message}")
        }
    }

    private fun sendRoute(route: Route) {
        val client = ble ?: return
        // A chunk frame is 8 + 4 + 500 bytes, so the link needs an ATT MTU of
        // 515 to carry a route at all. Say so plainly instead of queueing
        // frames the stack will refuse.
        if (!client.mtuFitsChunks) {
            report(
                "The link's ATT MTU is ${client.attMtu}; TPATH needs 515 to carry a route",
            )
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

        // The polyline travels in chunks of at most 500 bytes.
        val chunks = polylineBytes.toList().chunked(Tpath.MAX_CHUNK_PAYLOAD)
            .ifEmpty { listOf(listOf<Byte>()) }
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
        routeId++
        // The new route has its own cameras: re-send the selection instead of
        // leaving the watch showing one from the old route.
        hazards.reset()
    }

    private fun sendBasemap(basemap: com.wayfinder.companion.model.Basemap) {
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

    private fun onFix(fix: Fix) {
        if (!online) {
            // The offline session walks its own position along its own route.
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
    }

    /** Push one position, at most one a second. */
    private fun sendFix(
        latitude: Double,
        longitude: Double,
        speedCms: Int,
        bearingDeg: Float,
        accuracyCm: Int,
        satellites: Int,
    ) {
        val now = System.currentTimeMillis()
        if (now - lastFixAt < FIX_INTERVAL_MS) {
            return
        }
        lastFixAt = now
        val flags = Tpath.FIX_VALID or Tpath.FIX_HAS_BEARING or Tpath.FIX_IS_MOVING
        ble?.sendUrgent(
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

        // The hazard is picked from the cached cameras, so this stays cheap
        // and can run on the fix thread; the fetch that fills the cache goes
        // to the worker.
        val hazard = hazards.update(
            nowMs = now,
            latitude = latitude,
            longitude = longitude,
            bearingDeg = bearingDeg.toDouble(),
            routePolyline = route?.polyline,
        )
        if (hazard != null) {
            ble?.send(hazard)
        }
        if (!worker.isShutdown) {
            if (hazards.needsCountry(now, latitude, longitude)) {
                worker.execute { resolveCountry(latitude, longitude) }
            }
            if (hazards.needsRefresh(now, latitude, longitude)) {
                worker.execute { hazards.refresh(latitude, longitude) }
            }
        }
    }

    /**
     * Look the country up once per session, and again after a border.
     *
     * The tracker keeps the answer; this only tells the user which way the
     * policy went, because an alert that never appears is the failure that is
     * hardest to notice.
     */
    private fun resolveCountry(latitude: Double, longitude: Double) {
        val code = hazards.resolveCountry(countries, latitude, longitude)
        val where = if (code != null) "in $code" else "with an unknown country"
        report("Speed-camera alerts are ${if (hazards.alertsEnabled()) "on" else "off"} $where")
    }

    /**
     * Walk a position along the generated route, once a second.
     *
     * The watch has no GNSS receiver of its own, so in the offline mode this
     * is the position it navigates from. It moves at 12 m/s, the same pace
     * the desktop harness uses.
     */
    private fun startSyntheticFixes(provider: OfflineProvider) {
        handler.removeCallbacks(fixTicker)
        fixTicker.provider = provider
        handler.post(fixTicker)
    }

    private val fixTicker = object : Runnable {
        var provider: OfflineProvider? = null

        override fun run() {
            val source = provider
            if (source != null && ble?.state == TpathBleClient.LinkState.CONNECTED) {
                val position = source.pointAt(syntheticAlong)
                sendFix(
                    position.latitude,
                    position.longitude,
                    1200,
                    position.bearingDeg,
                    800,
                    9,
                )
                syntheticAlong = (syntheticAlong + 12.0) % source.lengthM
            }
            handler.postDelayed(this, FIX_INTERVAL_MS)
        }
    }

    // -------------------------------------------------------- notifications

    private fun createNotificationChannel() {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.O) {
            return
        }
        val manager = getSystemService(NotificationManager::class.java)
        val channel = NotificationChannel(
            CHANNEL_ID,
            "Navigation",
            NotificationManager.IMPORTANCE_LOW,
        ).apply {
            description = "Keeps the trip-path link alive while navigating"
            setShowBadge(false)
        }
        manager.createNotificationChannel(channel)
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
            .setContentTitle("Trip path")
            .setContentText(text)
            .setSmallIcon(android.R.drawable.ic_menu_mylocation)
            .setContentIntent(pending)
            .setOngoing(true)
            .build()
    }

    private fun report(message: String) {
        Log.i(TAG, message)
        handler.post { listener?.onServiceEvent(message) }
    }

    private fun stateName(state: Int): String = when (state) {
        0 -> "booting"
        1 -> "idle"
        2 -> "connecting"
        3 -> "handshaking"
        4 -> "route ready"
        5 -> "loading the map"
        6 -> "navigating"
        7 -> "degraded"
        8 -> "sleeping"
        9 -> "in error"
        else -> "unknown"
    }

    /** Called by the activity so the user can see the session log. */
    fun setListener(listener: Listener?) {
        this.listener = listener
    }
}
