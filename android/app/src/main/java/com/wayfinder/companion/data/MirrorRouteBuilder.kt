package com.wayfinder.companion.data

import com.wayfinder.companion.model.LatLon
import com.wayfinder.companion.model.Route
import com.wayfinder.companion.model.RouteStep
import kotlin.math.abs
import kotlin.math.asin
import kotlin.math.atan2
import kotlin.math.cos
import kotlin.math.max
import kotlin.math.min
import kotlin.math.sin

/**
 * Builds a minimal TPATH route representing the single mirrored turn from a
 * Google Maps / Waze notification so the watch displays the exact arrow,
 * distance, street name, remaining distance and ETA without drawing a fake
 * straight line across the OSM basemap.
 *
 * Pure Kotlin: no Android imports.
 */
object MirrorRouteBuilder {

    private const val EARTH_RADIUS_M = 6_371_008.8
    private const val MIN_STEP_M = 20.0
    private const val MAX_TOTAL_M = 500_000.0
    private const val MIN_TAIL_GAP_M = 10.0

    /** Great-circle forward projection from `(lat, lon)` along `bearingDeg`. */
    fun offsetPoint(
        lat: Double,
        lon: Double,
        bearingDeg: Double,
        distanceM: Double,
    ): LatLon {
        val angularDist = distanceM / EARTH_RADIUS_M
        val brng = Math.toRadians(bearingDeg)
        val lat1 = Math.toRadians(lat)
        val lon1 = Math.toRadians(lon)

        val sinLat1 = sin(lat1)
        val cosLat1 = cos(lat1)
        val sinAd = sin(angularDist)
        val cosAd = cos(angularDist)

        val lat2 = asin((sinLat1 * cosAd + cosLat1 * sinAd * cos(brng)).coerceIn(-1.0, 1.0))
        val lon2 = lon1 + atan2(
            sin(brng) * sinAd * cosLat1,
            cosAd - sinLat1 * sin(lat2),
        )
        return LatLon(Math.toDegrees(lat2), Math.toDegrees(lon2))
    }

    /**
     * Build a mirrored [Route] anchored at the phone's current position.
     *
     * `geometryOnly = false` prevents the watch from painting a fake blue
     * line across real street tiles when only a turn notification is known.
     */
    fun build(
        turn: MirroredTurn,
        anchor: LatLon,
        bearingDeg: Double,
        routeId: Int,
    ): Route {
        val stepDistM = max(MIN_STEP_M, turn.distanceM.toDouble())
        val rawTotalM = (turn.remainingM ?: turn.distanceM).toDouble()
        val minEndM = if (turn.thenManeuver != null) stepDistM + 40.0 else stepDistM
        val totalDistM = min(MAX_TOTAL_M, max(minEndM, rawTotalM))

        val p1 = offsetPoint(anchor.latitude, anchor.longitude, bearingDeg, stepDistM)
        val points = ArrayList<LatLon>(4)
        points.add(anchor)
        points.add(p1)
        val steps = ArrayList<RouteStep>(2)
        steps.add(
            RouteStep(
                index = 0,
                maneuver = turn.maneuver,
                latitude = p1.latitude,
                longitude = p1.longitude,
                text = turn.street,
            ),
        )
        if (turn.thenManeuver != null) {
            val pThen = offsetPoint(anchor.latitude, anchor.longitude, bearingDeg, stepDistM + 40.0)
            points.add(pThen)
            steps.add(
                RouteStep(
                    index = 1,
                    maneuver = turn.thenManeuver,
                    latitude = pThen.latitude,
                    longitude = pThen.longitude,
                    text = "Then",
                ),
            )
        }
        if (totalDistM > minEndM + MIN_TAIL_GAP_M) {
            points.add(offsetPoint(anchor.latitude, anchor.longitude, bearingDeg, totalDistM))
        }

        val lats = points.map { it.latitude }
        val lons = points.map { it.longitude }
        val durationS = turn.etaSeconds ?: (totalDistM / 11.0).toInt()

        return Route(
            routeId = routeId,
            polyline = OfflineRoute.encodePolyline(points),
            pointCount = points.size,
            distanceM = totalDistM.toInt(),
            durationS = durationS.coerceAtLeast(0),
            steps = steps,
            south = lats.min(),
            west = lons.min(),
            north = lats.max(),
            east = lons.max(),
            geometryOnly = false,
            noBasemap = false,
        )
    }

    /** Throttle noisy notification updates before rebuilding/sending a route. */
    fun shouldRepublish(
        prev: MirroredTurn?,
        next: MirroredTurn,
        prevMs: Long,
        nowMs: Long,
    ): Boolean {
        if (prev == null) return true
        if (prev.maneuver != next.maneuver || prev.street != next.street ||
            prev.thenManeuver != next.thenManeuver
        ) return true

        val elapsed = nowMs - prevMs
        val distDelta = abs(next.distanceM - prev.distanceM)
        val distThresh = if (next.distanceM <= 150) 10 else 20
        if (distDelta >= distThresh && elapsed >= 1200L) return true

        if ((prev.etaSeconds != next.etaSeconds || prev.remainingM != next.remainingM) &&
            elapsed >= 5000L
        ) {
            return true
        }
        return false
    }
}
