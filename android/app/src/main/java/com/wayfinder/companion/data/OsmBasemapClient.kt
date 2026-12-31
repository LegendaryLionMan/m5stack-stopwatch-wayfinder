package com.wayfinder.companion.data

import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.util.Log
import com.wayfinder.companion.model.Basemap
import com.wayfinder.companion.model.LatLon
import com.wayfinder.companion.model.Route
import java.io.ByteArrayOutputStream
import java.net.HttpURLConnection
import java.net.URL
import java.util.LinkedHashMap
import java.util.concurrent.Callable
import java.util.concurrent.Executors

/**
 * Keyless light-mode 936x936 JPEG basemap stitched from OpenStreetMap tiles.
 *
 * Uses an in-memory 64-tile LRU cache (raw PNG bytes) and a 4-thread pool.
 * Falls back to a clean light street-grid JPEG when offline so Mirror Mode
 * keeps the navigation puck centered cleanly.
 */
class OsmBasemapClient {

    companion object {
        private const val TAG = "OsmBasemapClient"
        const val MAP_SIZE_PX = 468
        private const val JPEG_QUALITY = 68
        private const val MAX_CACHED_TILES = 64
        private const val TILE_TIMEOUT_MS = 3_500
        private const val USER_AGENT =
            "M5StackWayfinderCompanion/1.0 (+https://github.com/LegendaryLionMan/m5stack-stopwatch-wayfinder)"
    }

    private val pool = Executors.newFixedThreadPool(4)
    private val cacheLock = Any()
    private val tileCache = object : LinkedHashMap<String, ByteArray>(MAX_CACHED_TILES, 0.75f, true) {
        override fun removeEldestEntry(eldest: MutableMap.MutableEntry<String, ByteArray>?): Boolean =
            size > MAX_CACHED_TILES
    }

    /** Fetch a tile-stitched 936x936 basemap centered on [center]. */
    fun fetchAround(center: LatLon, mapId: Int, zoom: Int = 16): Basemap? {
        val vp = WebMercatorMath.viewportAround(center.latitude, center.longitude, zoom, MAP_SIZE_PX)
        val bitmap = Bitmap.createBitmap(MAP_SIZE_PX, MAP_SIZE_PX, Bitmap.Config.ARGB_8888)
        val canvas = Canvas(bitmap)
        canvas.drawColor(Color.rgb(237, 240, 246))

        val tileCount = 1 shl vp.zoom
        val tasks = ArrayList<Callable<Triple<Int, Int, ByteArray?>>>()
        for (ty in vp.ty0..vp.ty1) {
            for (tx in vp.tx0..vp.tx1) {
                val wrappedX = ((tx % tileCount) + tileCount) % tileCount
                tasks.add(Callable {
                    Triple(tx, ty, loadTile(vp.zoom, wrappedX, ty))
                })
            }
        }

        var loaded = 0
        try {
            val futures = pool.invokeAll(tasks)
            for (future in futures) {
                val (tx, ty, bytes) = try {
                    future.get()
                } catch (_: Exception) {
                    continue
                }
                if (bytes == null) continue
                val tile = BitmapFactory.decodeByteArray(bytes, 0, bytes.size) ?: continue
                val left = (tx * WebMercatorMath.TILE_PX - vp.originPxX).toFloat()
                val top = (ty * WebMercatorMath.TILE_PX - vp.originPxY).toFloat()
                canvas.drawBitmap(tile, left, top, null)
                tile.recycle()
                loaded++
            }
        } catch (error: Exception) {
            Log.w(TAG, "tile fetch interrupted: ${error.message}")
            bitmap.recycle()
            return null
        }

        if (loaded == 0) {
            bitmap.recycle()
            return null
        }

        return compress(bitmap, mapId, vp)
    }

    /**
     * Fit short routes (`<= 2.5 km` diagonal) into one map, or fetch a crisp
     * street-level FOLLOW patch around [focus] for longer routes.
     */
    fun fetchForRoute(route: Route, focus: LatLon, mapId: Int): Basemap? {
        val diagM = OfflineRoute.haversineM(route.south, route.west, route.north, route.east)
        return if (diagM <= 2500.0) {
            val center = LatLon(
                (route.south + route.north) * 0.5,
                (route.west + route.east) * 0.5,
            )
            val zoom = WebMercatorMath.chooseZoomForBounds(
                route.south,
                route.west,
                route.north,
                route.east,
                sizePx = MAP_SIZE_PX,
                minZoom = 11,
                maxZoom = 16,
            )
            fetchAround(center, mapId, zoom)
        } else {
            fetchAround(focus, mapId, zoom = 15)
        }
    }

    /** Light-mode offline fallback grid centered on [center]. */
    fun renderFallbackAround(center: LatLon, mapId: Int): Basemap? {
        val vp = WebMercatorMath.viewportAround(center.latitude, center.longitude, 16, MAP_SIZE_PX)
        val bitmap = Bitmap.createBitmap(MAP_SIZE_PX, MAP_SIZE_PX, Bitmap.Config.ARGB_8888)
        val canvas = Canvas(bitmap)
        canvas.drawColor(Color.rgb(237, 240, 246))

        val minor = Paint().apply {
            color = Color.rgb(220, 226, 236)
            style = Paint.Style.STROKE
            strokeWidth = 6f
            isAntiAlias = true
        }
        val major = Paint().apply {
            color = Color.WHITE
            style = Paint.Style.STROKE
            strokeWidth = 10f
            isAntiAlias = true
        }
        for (i in 0..14) {
            val p = i * 72f
            canvas.drawLine(p, 0f, p, MAP_SIZE_PX.toFloat(), minor)
            canvas.drawLine(0f, p, MAP_SIZE_PX.toFloat(), p, minor)
        }
        for (i in 0..6) {
            val p = i * 160f + 40f
            canvas.drawLine(p, 0f, p, MAP_SIZE_PX.toFloat(), major)
            canvas.drawLine(0f, p, MAP_SIZE_PX.toFloat(), p, major)
        }
        return compress(bitmap, mapId, vp)
    }

    fun shutdown() {
        pool.shutdownNow()
    }

    private fun compress(
        bitmap: Bitmap,
        mapId: Int,
        vp: WebMercatorMath.TileViewport,
    ): Basemap? {
        val out = ByteArrayOutputStream()
        val ok = bitmap.compress(Bitmap.CompressFormat.JPEG, JPEG_QUALITY, out)
        bitmap.recycle()
        if (!ok) return null
        val bytes = out.toByteArray()
        Log.i(TAG, "basemap mapId=$mapId z=${vp.zoom} ${bytes.size} B")
        return Basemap(
            mapId = mapId,
            jpeg = bytes,
            width = MAP_SIZE_PX,
            height = MAP_SIZE_PX,
            south = vp.south,
            west = vp.west,
            north = vp.north,
            east = vp.east,
        )
    }

    private fun loadTile(z: Int, x: Int, y: Int): ByteArray? {
        val key = "$z/$x/$y"
        synchronized(cacheLock) {
            tileCache[key]?.let { return it }
        }
        var conn: HttpURLConnection? = null
        return try {
            val url = "https://tile.openstreetmap.org/$key.png"
            conn = (URL(url).openConnection() as HttpURLConnection).apply {
                requestMethod = "GET"
                connectTimeout = TILE_TIMEOUT_MS
                readTimeout = TILE_TIMEOUT_MS
                setRequestProperty("User-Agent", USER_AGENT)
            }
            if (conn.responseCode !in 200..299) {
                return null
            }
            val bytes = conn.inputStream.use { it.readBytes() }
            synchronized(cacheLock) {
                tileCache[key] = bytes
            }
            bytes
        } catch (error: Exception) {
            Log.w(TAG, "tile $key failed: ${error.message}")
            null
        } finally {
            conn?.disconnect()
        }
    }
}
