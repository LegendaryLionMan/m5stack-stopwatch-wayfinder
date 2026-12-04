package com.wayfinder.companion.data

import com.wayfinder.tpath.Tpath
import com.wayfinder.tpath.TpathCodec
import kotlin.math.abs

/**
 * Decides which speed camera the watch should show, and whether the country
 * the phone is in allows the alert at all.
 *
 * It owns the Overpass cache and turns "camera ahead on the route" into a TPATH
 * HAZARD frame. The split is deliberate: [update] is pure and cheap, so it can
 * run on the thread that delivers the fix, while the blocking fetch and the
 * country lookup live in [refresh] and [resolveCountry], which the caller runs
 * on a worker.
 *
 * A frame comes back only when the selection changes or the shown distance has
 * moved by [RESEND_M], so the link stays quiet while the countdown still moves.
 *
 * No Android imports: the platform arrives through [CameraSource],
 * [CountryResolver] and [HazardLog], so the whole decision can be compiled and
 * checked on a plain JVM.
 */
class HazardTracker(
    private val source: CameraSource,
    private val policy: CountryPolicy = CountryPolicy(),
    private val log: HazardLog = NoopHazardLog,
) {

    companion object {
        private const val APPEAR_M = 300.0
        private const val CLEAR_M = 350.0
        private const val RETRY_MS = 60_000L
        private const val OFF_ROUTE_M = 60.0
        private const val RESEND_M = 25

        /** How far the fix may drift before the country is looked up again. */
        private const val COUNTRY_BOX_DEG = 0.5
        private const val COUNTRY_RETRY_MS = 60_000L
    }

    private var cameras: List<SpeedCamera> = emptyList()
    private var boxSouth = 0.0
    private var boxNorth = 0.0
    private var boxWest = 0.0
    private var boxEast = 0.0
    private var haveBox = false
    private var lastAttemptAt = 0L
    private var active: Pick? = null

    private var countryCode: String? = null
    private var haveCountry = false
    private var countryLat = 0.0
    private var countryLon = 0.0
    private var countryAttemptAt = 0L

    /** The decoded route, kept so a fix a second does not re-decode it. */
    private var cachedPolyline: String? = null
    private var cachedPoints: DoubleArray? = null

    // ------------------------------------------------------------- country

    /**
     * True when the country the phone is in allows alerts.
     *
     * Before the first lookup, and after one that failed, the policy's default
     * applies: an unknown country alerts.
     */
    @Synchronized
    fun alertsEnabled(): Boolean = policy.alertsFor(if (haveCountry) countryCode else null)

    /**
     * True when a country lookup is due.
     *
     * Once per session, then again when the fix has left the half-degree box
     * around the last lookup — a border crossing, not a junction. An unknown
     * country is retried after [COUNTRY_RETRY_MS], so a phone that regains a
     * geocoder backend picks the policy up without a new session.
     */
    @Synchronized
    fun needsCountry(nowMs: Long, latitude: Double, longitude: Double): Boolean {
        if (nowMs - countryAttemptAt < COUNTRY_RETRY_MS) {
            return false
        }
        if (!haveCountry || countryCode == null) {
            return true
        }
        return latitude < countryLat - COUNTRY_BOX_DEG ||
            latitude > countryLat + COUNTRY_BOX_DEG ||
            longitude < countryLon - COUNTRY_BOX_DEG ||
            longitude > countryLon + COUNTRY_BOX_DEG
    }

    /**
     * Blocking: call it from a worker thread.
     *
     * Returns the resolved code, or null when the country could not be
     * determined — which leaves the alerts on.
     */
    fun resolveCountry(
        resolver: CountryResolver,
        latitude: Double,
        longitude: Double,
    ): String? {
        // The attempt is recorded before the lookup, so the fixes that arrive
        // while it is in flight do not each queue another one.
        synchronized(this) { countryAttemptAt = System.currentTimeMillis() }
        // The lookup deliberately runs outside the lock: update() is called
        // from the thread that delivers the fix, and it must never wait for
        // the geocoder.
        val code = try {
            resolver.countryAt(latitude, longitude)
        } catch (e: Exception) {
            log.warn("the country lookup failed: ${e.message}")
            null
        }
        val normalized = code?.trim()?.uppercase()?.takeIf { it.isNotEmpty() }
        synchronized(this) {
            countryCode = normalized
            haveCountry = true
            countryLat = latitude
            countryLon = longitude
            log.info(
                "country ${normalized ?: "unknown"}: " +
                    "alerts ${if (alertsEnabled()) "on" else "off"}",
            )
        }
        return normalized
    }

    // ------------------------------------------------------------- cameras

    /** True when the fix left the cached box and a refetch is due. */
    @Synchronized
    fun needsRefresh(nowMs: Long, latitude: Double, longitude: Double): Boolean {
        // Nothing to fetch while the country does not alert: the cameras would
        // never be shown, and the query would only cost the user data.
        if (!alertsEnabled()) {
            return false
        }
        if (haveBox && !outsideBox(latitude, longitude)) {
            return false
        }
        return nowMs - lastAttemptAt >= RETRY_MS
    }

    /** Blocking: call it from a worker thread. */
    fun refresh(latitude: Double, longitude: Double) {
        // The attempt is recorded before the fetch, so the fixes that arrive
        // while it is in flight do not each queue another query.
        synchronized(this) { lastAttemptAt = System.currentTimeMillis() }
        if (!alertsEnabled()) {
            // The country changed while this fetch was queued. There is
            // nothing to show, so do not spend a query on it.
            return
        }
        // The fetch deliberately runs outside the lock: update() is called from
        // the thread that delivers the fix, and it must never wait for the
        // network.
        val fetched = try {
            source.fetch(latitude, longitude)
        } catch (e: Exception) {
            log.warn("the camera fetch failed: ${e.message}")
            emptyList()
        }
        synchronized(this) {
            val box = CameraCell.box(latitude, longitude)
            boxSouth = box[0]
            boxNorth = box[1]
            boxWest = box[2]
            boxEast = box[3]
            haveBox = true
            if (fetched.isNotEmpty()) {
                cameras = fetched
                log.info("${fetched.size} cameras in the box")
            }
        }
    }

    /**
     * The frame to send, or null when nothing on the watch has to change.
     *
     * `nowMs` and `bearingDeg` are part of the call contract the service uses;
     * the speed-camera selection needs neither, because the direction test
     * compares the camera's tag with the bearing from the fix to the camera
     * along the route.
     */
    @Suppress("UNUSED_PARAMETER")
    @Synchronized
    fun update(
        nowMs: Long,
        latitude: Double,
        longitude: Double,
        bearingDeg: Double,
        routePolyline: String?,
    ): TpathCodec.Frame? {
        if (!alertsEnabled()) {
            // The country does not alert: take the pill down once, then stay
            // quiet. Only a frame that changes something is worth the link.
            val showing = active != null
            active = null
            return if (showing) clearFrame() else null
        }
        val picked = pick(latitude, longitude, routePolyline)
        val previous = active
        if (picked == null) {
            if (previous == null) {
                return null
            }
            active = null
            return clearFrame()
        }
        // The same camera, still within a few metres of what the watch shows:
        // there is nothing new to say.
        if (previous != null && previous.camera === picked.camera &&
            abs(picked.distanceM - previous.distanceM) < RESEND_M
        ) {
            return null
        }
        active = picked
        return TpathCodec.hazard(
            kind = Tpath.HAZARD_SPEED_CAMERA,
            speedLimitKmh = picked.camera.limitKmh,
            distanceM = picked.distanceM,
            latE7 = (picked.camera.latitude * 1e7).toInt(),
            lonE7 = (picked.camera.longitude * 1e7).toInt(),
        )
    }

    /** Forget the current selection, so the next update re-sends it. */
    @Synchronized
    fun reset() {
        active = null
    }

    private fun clearFrame(): TpathCodec.Frame =
        TpathCodec.hazard(Tpath.HAZARD_NONE, 0, 0, 0, 0)

    private fun outsideBox(latitude: Double, longitude: Double): Boolean =
        latitude < boxSouth || latitude > boxNorth ||
            longitude < boxWest || longitude > boxEast

    private data class Pick(val camera: SpeedCamera, val distanceM: Int)

    private fun pick(
        latitude: Double,
        longitude: Double,
        routePolyline: String?,
    ): Pick? {
        // No route, no alert: the camera has to be ahead on the route.
        val polyline = routePolyline ?: return null
        val points = decodedRoute(polyline) ?: return null
        val (hereAlong, hereOff) = RouteProjection.project(points, latitude, longitude)
        if (hereOff > OFF_ROUTE_M) {
            return null
        }

        var best: Pick? = null
        for (camera in cameras) {
            val (camAlong, camOff) =
                RouteProjection.project(points, camera.latitude, camera.longitude)
            if (camOff > OFF_ROUTE_M) {
                continue
            }
            val gap = camAlong - hereAlong
            if (gap <= 0.0) {
                continue
            }
            if (camera.directionDeg >= 0) {
                val travel = RouteProjection.bearingDeg(
                    latitude, longitude, camera.latitude, camera.longitude,
                )
                if (!RouteProjection.withinBearing(
                        camera.directionDeg.toDouble(), travel, 90.0,
                    )
                ) {
                    continue
                }
            }
            // The camera the watch already shows keeps its alert a little
            // longer, so it cannot flicker at the boundary.
            val limit = if (active?.camera === camera) CLEAR_M else APPEAR_M
            if (gap > limit) {
                continue
            }
            val candidate = Pick(camera, gap.toInt())
            if (best == null || candidate.distanceM < best.distanceM) {
                best = candidate
            }
        }
        return best
    }

    private fun decodedRoute(polyline: String): DoubleArray? {
        if (polyline === cachedPolyline) {
            return cachedPoints
        }
        val points = TpathCodec.decodePolyline(polyline) ?: return null
        cachedPolyline = polyline
        cachedPoints = points
        return points
    }
}
