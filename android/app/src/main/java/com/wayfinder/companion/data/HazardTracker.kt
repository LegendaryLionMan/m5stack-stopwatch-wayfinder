package com.wayfinder.companion.data

import android.util.Log
import com.wayfinder.tpath.Tpath
import com.wayfinder.tpath.TpathCodec
import kotlin.math.abs

/**
 * Decides which speed camera the watch should show.
 *
 * It owns the Overpass cache and turns "camera ahead on the route" into a TPATH
 * HAZARD frame. The split is deliberate: [update] is pure and cheap, so it can
 * run on the thread that delivers the fix, while the blocking fetch lives in
 * [refresh], which the caller runs on a worker.
 *
 * A frame comes back only when the selection changes or the shown distance has
 * moved by [RESEND_M], so the link stays quiet while the countdown still moves.
 */
class HazardTracker(private val client: OsmSpeedCameraClient = OsmSpeedCameraClient()) {

    companion object {
        private const val TAG = "HazardTracker"
        private const val APPEAR_M = 300.0
        private const val CLEAR_M = 350.0
        private const val RETRY_MS = 60_000L
        private const val OFF_ROUTE_M = 60.0
        private const val RESEND_M = 25
    }

    private var cameras: List<SpeedCamera> = emptyList()
    private var boxSouth = 0.0
    private var boxNorth = 0.0
    private var boxWest = 0.0
    private var boxEast = 0.0
    private var haveBox = false
    private var lastAttemptAt = 0L
    private var active: Pick? = null

    /** The decoded route, kept so a fix a second does not re-decode it. */
    private var cachedPolyline: String? = null
    private var cachedPoints: DoubleArray? = null

    /** True when the fix left the cached box and a refetch is due. */
    @Synchronized
    fun needsRefresh(nowMs: Long, latitude: Double, longitude: Double): Boolean {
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
        // The fetch deliberately runs outside the lock: update() is called from
        // the thread that delivers the fix, and it must never wait for the
        // network.
        val fetched = try {
            client.fetch(latitude, longitude)
        } catch (e: Exception) {
            Log.w(TAG, "the camera fetch failed: ${e.message}")
            emptyList()
        }
        synchronized(this) {
            val box = OsmSpeedCameraClient.cellBox(latitude, longitude)
            boxSouth = box[0]
            boxNorth = box[1]
            boxWest = box[2]
            boxEast = box[3]
            haveBox = true
            if (fetched.isNotEmpty()) {
                cameras = fetched
                Log.i(TAG, "${fetched.size} cameras in the box")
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
        val picked = pick(latitude, longitude, routePolyline)
        val previous = active
        if (picked == null) {
            if (previous == null) {
                return null
            }
            active = null
            return TpathCodec.hazard(Tpath.HAZARD_NONE, 0, 0, 0, 0)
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
