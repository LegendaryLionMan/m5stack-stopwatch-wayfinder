package com.wayfinder.companion.data

import kotlin.math.abs
import kotlin.math.atan2
import kotlin.math.cos
import kotlin.math.sin
import kotlin.math.sqrt

/**
 * Projects a point onto a route polyline.
 *
 * `points` is the flat [lat, lon, lat, lon, ...] array of degrees that
 * `TpathCodec.decodePolyline` produces. The maths is a local equirectangular
 * approximation, which is accurate to well under a metre over the few hundred
 * metres that matter for a camera warning.
 */
object RouteProjection {

    private const val EARTH_M = 6371000.0

    /** Returns (along-route metres of the closest point, perpendicular metres). */
    fun project(points: DoubleArray, latitude: Double, longitude: Double): Pair<Double, Double> {
        if (points.size < 4) {
            return 0.0 to Double.MAX_VALUE
        }
        var bestOff = Double.MAX_VALUE
        var bestAlong = 0.0
        var along = 0.0
        var i = 0
        while (i + 3 < points.size) {
            val lat1 = points[i]
            val lon1 = points[i + 1]
            val lat2 = points[i + 2]
            val lon2 = points[i + 3]
            val segLen = distanceM(lat1, lon1, lat2, lon2)
            val (t, off) = projectOnSegment(lat1, lon1, lat2, lon2, latitude, longitude)
            if (off < bestOff) {
                bestOff = off
                bestAlong = along + t * segLen
            }
            along += segLen
            i += 2
        }
        return bestAlong to bestOff
    }

    /** Great-circle distance in metres. */
    fun distanceM(lat1: Double, lon1: Double, lat2: Double, lon2: Double): Double {
        val dLat = Math.toRadians(lat2 - lat1)
        val dLon = Math.toRadians(lon2 - lon1)
        val a = sin(dLat / 2) * sin(dLat / 2) +
            cos(Math.toRadians(lat1)) * cos(Math.toRadians(lat2)) *
            sin(dLon / 2) * sin(dLon / 2)
        return 2 * EARTH_M * atan2(sqrt(a), sqrt(1 - a))
    }

    /** Compass bearing from one point to another, in degrees 0..359. */
    fun bearingDeg(lat1: Double, lon1: Double, lat2: Double, lon2: Double): Double {
        val phi1 = Math.toRadians(lat1)
        val phi2 = Math.toRadians(lat2)
        val dLon = Math.toRadians(lon2 - lon1)
        val y = sin(dLon) * cos(phi2)
        val x = cos(phi1) * sin(phi2) - sin(phi1) * cos(phi2) * cos(dLon)
        return (Math.toDegrees(atan2(y, x)) + 360.0) % 360.0
    }

    /** Smallest signed difference between two bearings, in degrees. */
    fun bearingDelta(a: Double, b: Double): Double {
        var d = (a - b) % 360.0
        if (d > 180.0) d -= 360.0
        if (d < -180.0) d += 360.0
        return d
    }

    private fun projectOnSegment(
        lat1: Double,
        lon1: Double,
        lat2: Double,
        lon2: Double,
        lat: Double,
        lon: Double,
    ): Pair<Double, Double> {
        val cosLat = cos(Math.toRadians((lat1 + lat2) / 2))
        val ax = (lon2 - lon1) * cosLat
        val ay = lat2 - lat1
        val bx = (lon - lon1) * cosLat
        val by = lat - lat1
        val len2 = ax * ax + ay * ay
        val t = if (len2 <= 0.0) 0.0 else ((ax * bx + ay * by) / len2).coerceIn(0.0, 1.0)
        val dx = bx - t * ax
        val dy = by - t * ay
        val offDeg = sqrt(dx * dx + dy * dy)
        return t to offDeg * Math.toRadians(1.0) * EARTH_M
    }

    /** True when [a] and [b] are within [limitDeg] of each other. */
    fun withinBearing(a: Double, b: Double, limitDeg: Double): Boolean =
        abs(bearingDelta(a, b)) <= limitDeg
}
