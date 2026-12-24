package com.wayfinder.companion.data

import kotlin.math.PI
import kotlin.math.abs
import kotlin.math.atan
import kotlin.math.cos
import kotlin.math.exp
import kotlin.math.floor
import kotlin.math.ln
import kotlin.math.max
import kotlin.math.min
import kotlin.math.tan

/**
 * Web Mercator math matching `core/geo.cpp` so OSM tile viewports align
 * pixel-for-pixel with the watch's `geo::project_e7`.
 *
 * Pure Kotlin: no Android imports.
 */
object WebMercatorMath {

    const val TILE_PX = 256
    private const val MAX_LAT = 85.05112878

    data class TileViewport(
        val zoom: Int,
        val sizePx: Int,
        val originPxX: Int,
        val originPxY: Int,
        val tx0: Int,
        val ty0: Int,
        val tx1: Int,
        val ty1: Int,
        val south: Double,
        val west: Double,
        val north: Double,
        val east: Double,
    )

    fun mercatorX(lonDeg: Double): Double = (lonDeg + 180.0) / 360.0

    fun mercatorY(latDeg: Double): Double {
        val lat = latDeg.coerceIn(-MAX_LAT, MAX_LAT)
        val rad = Math.toRadians(lat)
        return (1.0 - ln(tan(rad) + 1.0 / cos(rad)) / PI) / 2.0
    }

    fun lonFromMercatorX(mx: Double): Double = mx * 360.0 - 180.0

    fun latFromMercatorY(my: Double): Double {
        val n = PI * (1.0 - 2.0 * my)
        return Math.toDegrees(atan(0.5 * (exp(n) - exp(-n))))
    }

    fun viewportAround(
        centerLat: Double,
        centerLon: Double,
        zoom: Int,
        sizePx: Int = 936,
    ): TileViewport {
        val z = zoom.coerceIn(0, 19)
        val worldPx = (TILE_PX.toLong() shl z).toDouble()
        val maxTile = (1 shl z) - 1

        val cx = mercatorX(centerLon) * worldPx
        val cy = mercatorY(centerLat) * worldPx
        val half = sizePx / 2.0

        val rawOriginX = (cx - half).toInt()
        val rawOriginY = (cy - half).toInt().coerceIn(0, max(0, (worldPx - sizePx).toInt()))

        val tx0 = floor(rawOriginX.toDouble() / TILE_PX).toInt()
        val ty0 = floor(rawOriginY.toDouble() / TILE_PX).toInt().coerceIn(0, maxTile)
        val tx1 = floor((rawOriginX + sizePx - 1).toDouble() / TILE_PX).toInt()
        val ty1 = floor((rawOriginY + sizePx - 1).toDouble() / TILE_PX).toInt().coerceIn(0, maxTile)

        val west = lonFromMercatorX(rawOriginX.toDouble() / worldPx)
        val east = lonFromMercatorX((rawOriginX + sizePx - 1).toDouble() / worldPx)
        val north = latFromMercatorY(rawOriginY.toDouble() / worldPx)
        val south = latFromMercatorY((rawOriginY + sizePx - 1).toDouble() / worldPx)

        return TileViewport(
            zoom = z,
            sizePx = sizePx,
            originPxX = rawOriginX,
            originPxY = rawOriginY,
            tx0 = tx0,
            ty0 = ty0,
            tx1 = tx1,
            ty1 = ty1,
            south = south,
            west = west,
            north = north,
            east = east,
        )
    }

    fun chooseZoomForBounds(
        south: Double,
        west: Double,
        north: Double,
        east: Double,
        sizePx: Int = 936,
        minZoom: Int = 11,
        maxZoom: Int = 16,
    ): Int {
        val dx = abs(mercatorX(east) - mercatorX(west)).coerceAtLeast(1e-7)
        val dy = abs(mercatorY(south) - mercatorY(north)).coerceAtLeast(1e-7)
        // Leave comfortable visual padding (~70% of viewport width/height).
        val usable = sizePx * 0.70
        for (z in maxZoom downTo minZoom) {
            val worldPx = (TILE_PX.toLong() shl z).toDouble()
            if (dx * worldPx <= usable && dy * worldPx <= usable) {
                return z
            }
        }
        return minZoom
    }

    fun isNearEdge(
        lat: Double,
        lon: Double,
        south: Double,
        west: Double,
        north: Double,
        east: Double,
        marginFraction: Double = 0.28,
    ): Boolean {
        val dLat = north - south
        val dLon = east - west
        if (dLat <= 0.0 || dLon <= 0.0) return true
        val u = (lon - west) / dLon
        val v = (north - lat) / dLat
        val m = marginFraction
        return u < m || u > (1.0 - m) || v < m || v > (1.0 - m)
    }
}
