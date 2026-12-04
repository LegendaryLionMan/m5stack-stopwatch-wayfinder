package com.wayfinder.companion.data

/**
 * One speed camera from OpenStreetMap.
 *
 * Pure Kotlin, like everything the hazard path shares with the checks: no
 * Android imports here, so the tracker can be compiled and exercised on a
 * plain JVM.
 */
data class SpeedCamera(
    val latitude: Double,
    val longitude: Double,
    /** The enforced limit, or 0 when the node carries no `maxspeed` tag. */
    val limitKmh: Int,
    /** Compass bearing the camera enforces, or -1 when the tag is absent. */
    val directionDeg: Int,
)

/**
 * The Overpass query box for a position, as `[south, north, west, east]`.
 *
 * It is centred on the 0.01 degree cell the position falls in (about 1.1 km),
 * never on the position itself: the server learns which cell the phone is in,
 * not where it is. The tracker caches by this box, so it has to be the same
 * box the query uses.
 */
object CameraCell {

    const val CELL_DEG = 0.01
    const val BOX_DEG = 0.03

    fun box(latitude: Double, longitude: Double): DoubleArray {
        val cellLat = Math.round(latitude / CELL_DEG) * CELL_DEG
        val cellLon = Math.round(longitude / CELL_DEG) * CELL_DEG
        return doubleArrayOf(
            cellLat - BOX_DEG,
            cellLat + BOX_DEG,
            cellLon - BOX_DEG,
            cellLon + BOX_DEG,
        )
    }
}

/**
 * Where the tracker gets its cameras.
 *
 * Blocking by contract: the caller runs [fetch] on a worker. The interface is
 * what lets the checks feed the tracker a fixed list instead of a network.
 */
interface CameraSource {
    fun fetch(latitude: Double, longitude: Double): List<SpeedCamera>
}
