package com.wayfinder.companion.model

/** A WGS84 coordinate. */
data class LatLon(val latitude: Double, val longitude: Double) {
    fun latE7(): Int = (latitude * 1e7).toInt()
    fun lonE7(): Int = (longitude * 1e7).toInt()
}

/** One turn-by-turn instruction. */
data class RouteStep(
    val index: Int,
    val maneuver: Int,
    val latitude: Double,
    val longitude: Double,
    val text: String,
)

/** A rendered basemap, ready to be sent to the watch. */
data class Basemap(
    val mapId: Int,
    val jpeg: ByteArray,
    val width: Int,
    val height: Int,
    val south: Double,
    val west: Double,
    val north: Double,
    val east: Double,
) {
    // ByteArray needs structural equality spelled out.
    override fun equals(other: Any?): Boolean {
        if (this === other) return true
        if (other !is Basemap) return false
        return mapId == other.mapId && width == other.width && height == other.height &&
            south == other.south && west == other.west && north == other.north &&
            east == other.east && jpeg.contentEquals(other.jpeg)
    }

    override fun hashCode(): Int {
        var result = mapId
        result = 31 * result + jpeg.contentHashCode()
        result = 31 * result + width
        result = 31 * result + height
        return result
    }
}

/**
 * A route from the origin to the destination.
 *
 * `geometryOnly` says the basemap does not contain the route, so the watch
 * has to draw it from [polyline] itself. `noBasemap` says no basemap will
 * follow at all.
 */
data class Route(
    val routeId: Int,
    val polyline: String,
    val pointCount: Int,
    val distanceM: Int,
    val durationS: Int,
    val steps: List<RouteStep>,
    val south: Double,
    val west: Double,
    val north: Double,
    val east: Double,
    val geometryOnly: Boolean,
    val noBasemap: Boolean,
)

/** A position report from the phone's location provider. */
data class Fix(
    val latitude: Double,
    val longitude: Double,
    val speedCms: Int,
    val bearingDeg: Float,
    val accuracyCm: Int,
    val unixTime: Long,
    val satellites: Int,
) {
    val valid: Boolean get() = true
}
