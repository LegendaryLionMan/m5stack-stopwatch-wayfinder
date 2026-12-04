package com.wayfinder.companion.data

import com.wayfinder.companion.model.LatLon
import com.wayfinder.companion.model.Route
import com.wayfinder.companion.model.RouteStep
import com.wayfinder.tpath.Tpath
import kotlin.math.asin
import kotlin.math.atan2
import kotlin.math.cos
import kotlin.math.min
import kotlin.math.roundToInt
import kotlin.math.sin
import kotlin.math.sqrt

/**
 * The geometry of the offline route.
 *
 * Pure Kotlin on purpose: no Android imports, so this file can be compiled
 * and checked on a plain JVM against the desktop reference
 * (`tools/fake_phone.py`) — the implementation that has already driven a real
 * watch over real BLE. The polyline encoding, the distances and the bearings
 * must agree with it exactly; a sign error in the encoder would corrupt the
 * route on the watch and be painful to diagnose from the device's log.
 */
object OfflineRoute {

    /**
     * The shape of the drive, as (dlat, dlon) legs. The legs are scaled so
     * that the route starts at the origin and ends at the destination the user
     * typed.
     */
    private val LEGS = listOf(
        0.0 to 0.0045,   // east
        0.0045 to 0.0,   // north
        0.0045 to 0.0030,   // east
        0.0030 to 0.0040,   // north
        0.0030 to 0.0020,   // east
    )

    private const val SHAPE_DLAT = 0.0150
    private const val SHAPE_DLON = 0.0135

    /** The legs are sampled about every this many metres. */
    private const val SAMPLE_M = 20.0

    /** The map is padded around the route so the driver is not on its edge. */
    const val PAD = 0.3

    /** A built route: the wire model and the points it was built from. */
    class Built(val route: Route, val points: List<LatLon>)

    /**
     * A position on the route.
     *
     * An explicit type rather than a `Triple`: the standalone Kotlin
     * compiler that verify.sh uses is older than the three-component
     * `Triple`, and this file has to compile with it.
     */
    class Position(val latitude: Double, val longitude: Double, val bearingDeg: Float)

    /** Build the route between two points. */
    fun build(origin: LatLon, destination: LatLon): Built {
        val dLat = destination.latitude - origin.latitude
        val dLon = destination.longitude - origin.longitude
        val scaleLat = if (dLat == 0.0) 1.0 else dLat / SHAPE_DLAT
        val scaleLon = if (dLon == 0.0) 1.0 else dLon / SHAPE_DLON

        val points = mutableListOf<LatLon>()
        val steps = mutableListOf<RouteStep>()
        var current = LatLon(origin.latitude, origin.longitude)
        points.add(current)

        var index = 0
        for ((shapeLat, shapeLon) in LEGS) {
            val next = LatLon(
                current.latitude + shapeLat * scaleLat,
                current.longitude + shapeLon * scaleLon,
            )
            val legLength = haversineM(
                current.latitude, current.longitude,
                next.latitude, next.longitude,
            )
            // A straight leg is sampled every ~20 m so the projection and the
            // progress maths have something realistic to work with.
            val samples = maxOf(2, (legLength / SAMPLE_M).toInt())
            for (k in 1..samples) {
                val t = k.toDouble() / samples
                points.add(
                    LatLon(
                        current.latitude + (next.latitude - current.latitude) * t,
                        current.longitude + (next.longitude - current.longitude) * t,
                    ),
                )
            }
            val heading = if (shapeLon != 0.0) "east" else "north"
            val maneuver = when {
                index == 0 -> Tpath.MAN_DEPART
                shapeLon != 0.0 -> Tpath.MAN_TURN_RIGHT
                else -> Tpath.MAN_TURN_LEFT
            }
            steps.add(
                RouteStep(
                    index = index,
                    maneuver = maneuver,
                    latitude = next.latitude,
                    longitude = next.longitude,
                    text = "Head $heading for ${legLength.toInt()} m",
                ),
            )
            index++
            current = next
        }
        steps.add(
            RouteStep(
                index = index,
                maneuver = Tpath.MAN_ARRIVE,
                latitude = current.latitude,
                longitude = current.longitude,
                text = "Destination reached",
            ),
        )

        val lats = points.map { it.latitude }
        val lons = points.map { it.longitude }
        val distance = lengthM(points)
        val route = Route(
            routeId = 1,
            polyline = encodePolyline(points),
            pointCount = points.size,
            distanceM = distance.toInt(),
            durationS = (distance / 10.0).toInt(),
            steps = steps.toList(),
            south = lats.min(),
            west = lons.min(),
            north = lats.max(),
            east = lons.max(),
            // The basemap is drawn without the route, so the watch draws the
            // route itself from the polyline and the two never disagree.
            geometryOnly = true,
            noBasemap = false,
        )
        return Built(route, points.toList())
    }

    /** The bounds the basemap covers: the route's, padded on every side. */
    fun paddedBounds(route: Route): DoubleArray {
        val dLat = (route.north - route.south) * PAD
        val dLon = (route.east - route.west) * PAD
        return doubleArrayOf(
            route.south - dLat,
            route.west - dLon,
            route.north + dLat,
            route.east + dLon,
        )
    }

    /** The total length of a polyline, in metres. */
    fun lengthM(points: List<LatLon>): Double {
        var total = 0.0
        for (i in 1 until points.size) {
            total += haversineM(
                points[i - 1].latitude, points[i - 1].longitude,
                points[i].latitude, points[i].longitude,
            )
        }
        return total
    }

    /**
     * The position and the bearing at a distance along the route.
     *
     * The watch has no GNSS receiver, so in the offline mode this is the
     * position it navigates from.
     */
    fun pointAt(points: List<LatLon>, alongM: Double): Position {
        var acc = 0.0
        for (i in 1 until points.size) {
            val a = points[i - 1]
            val b = points[i]
            val segment = haversineM(a.latitude, a.longitude, b.latitude, b.longitude)
            if (acc + segment >= alongM || i == points.size - 1) {
                val t = if (segment <= 0.0) 0.0 else min(1.0, (alongM - acc) / segment)
                val lat = a.latitude + (b.latitude - a.latitude) * t
                val lon = a.longitude + (b.longitude - a.longitude) * t
                return Position(lat, lon, bearingDeg(a, b))
            }
            acc += segment
        }
        val last = points.last()
        return Position(last.latitude, last.longitude, 0f)
    }

    /** The great-circle distance between two points, in metres. */
    fun haversineM(lat1: Double, lon1: Double, lat2: Double, lon2: Double): Double {
        val r = 6371008.8
        val p1 = Math.toRadians(lat1)
        val p2 = Math.toRadians(lat2)
        val dp = Math.toRadians(lat2 - lat1)
        val dl = Math.toRadians(lon2 - lon1)
        val h = sin(dp / 2) * sin(dp / 2) + cos(p1) * cos(p2) * sin(dl / 2) * sin(dl / 2)
        return 2 * r * asin(sqrt(h))
    }

    /** The bearing from one point to another, in degrees clockwise from north. */
    fun bearingDeg(a: LatLon, b: LatLon): Float {
        val lat1 = Math.toRadians(a.latitude)
        val lat2 = Math.toRadians(b.latitude)
        val lon1 = Math.toRadians(a.longitude)
        val lon2 = Math.toRadians(b.longitude)
        val y = sin(lon2 - lon1) * cos(lat2)
        val x = cos(lat1) * sin(lat2) - sin(lat1) * cos(lat2) * cos(lon2 - lon1)
        var degrees = Math.toDegrees(atan2(y, x))
        // Normalise into 0..360 without the remainder operator, which is not
        // defined for the floating point types in Kotlin.
        while (degrees < 0.0) {
            degrees += 360.0
        }
        while (degrees >= 360.0) {
            degrees -= 360.0
        }
        return degrees.toFloat()
    }

    /**
     * Encode (lat, lon) pairs with Google's polyline algorithm, precision
     * 1e5 — the same string the Routes API returns.
     */
    fun encodePolyline(points: List<LatLon>): String {
        val out = StringBuilder()
        var prevLat = 0
        var prevLon = 0
        for (point in points) {
            val lat = (point.latitude * 1e5).roundToInt()
            val lon = (point.longitude * 1e5).roundToInt()
            encodeValue(lat - prevLat, out)
            encodeValue(lon - prevLon, out)
            prevLat = lat
            prevLon = lon
        }
        return out.toString()
    }

    private fun encodeValue(value: Int, out: StringBuilder) {
        var v = if (value < 0) (value shl 1).inv() else (value shl 1)
        while (v >= 0x20) {
            out.append((((0x20 or (v and 0x1F)) + 63).toChar()))
            v = v shr 5
        }
        out.append((v + 63).toChar())
    }
}
