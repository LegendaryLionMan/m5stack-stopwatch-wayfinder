package com.wayfinder.companion.data

import android.util.Log
import com.wayfinder.companion.model.Basemap
import com.wayfinder.companion.model.Route
import java.io.ByteArrayOutputStream
import java.net.HttpURLConnection
import java.net.URL
import java.net.URLEncoder

/**
 * The Google Static Maps client.
 *
 * The image is rendered on the phone and pushed to the watch, which has no
 * map data of its own and no way to reach Google's servers. The API key
 * stays on the phone.
 */
class GoogleStaticMapsClient(private val apiKey: String) {

    companion object {
        private const val TAG = "StaticMapsClient"
        const val ENDPOINT = "https://maps.googleapis.com/maps/api/staticmap"

        /**
         * The panel is 468x468 but the watch is given a larger image so it
         * can pan inside it while following the driver. `scale=2` returns
         * 936x936 pixels for the same geographic bounds.
         */
        const val PANEL_SIZE = 468
        const val SCALE = 2

        /** The maximum URL length the Static Maps API accepts. */
        const val MAX_URL_LENGTH = 16384
    }

    /**
     * Render the basemap for [route]. Returns null when the API refuses the
     * request; the caller then falls back to geometry-only navigation.
     *
     * The map is padded around the route: the watch centres the driver on
     * the map, and without the padding the driver would be pressed against
     * its edge.
     */
    fun fetchBasemap(route: Route, zoom: Int = 15): Basemap? {
        val pad = 0.3
        val dLat = (route.north - route.south) * pad
        val dLon = (route.east - route.west) * pad
        val south = route.south - dLat
        val west = route.west - dLon
        val north = route.north + dLat
        val east = route.east + dLon

        val path = "weight:5|color:0x2E9BFF|opacity:1.0|enc:" + route.polyline
        val visible = "$south,$west|$north,$east"
        val params = listOf(
            "size" to "${PANEL_SIZE}x${PANEL_SIZE}",
            "scale" to SCALE.toString(),
            "format" to "jpeg",
            "maptype" to "roadmap",
            "colorscheme" to "dark",
            "path" to path,
            "visible" to visible,
            "zoom" to zoom.toString(),
            "key" to apiKey,
        ).joinToString("&") { (k, v) ->
            "$k=" + URLEncoder.encode(v, "UTF-8").replace("+", "%20")
                .replace("%2C", ",").replace("%3A", ":").replace("%2F", "/")
                .replace("%7C", "|")
        }
        val url = "$ENDPOINT?$params"
        if (url.length > MAX_URL_LENGTH) {
            Log.w(TAG, "the Static Maps URL is ${url.length} characters; too long")
            return null
        }

        val connection = (URL(url).openConnection() as HttpURLConnection).apply {
            requestMethod = "GET"
            connectTimeout = 15_000
            readTimeout = 30_000
            setRequestProperty("User-Agent", "trip-path-companion/1")
        }
        try {
            val code = connection.responseCode
            if (code !in 200..299) {
                Log.w(TAG, "the Static Maps API returned $code")
                return null
            }
            val body = connection.inputStream.use { it.readBytes() }
            if (body.size < 2 || body[0] != 0xFF.toByte() || body[1] != 0xD8.toByte()) {
                Log.w(TAG, "the Static Maps API did not return a JPEG")
                return null
            }
            Log.i(TAG, "basemap: ${body.size} bytes")
            return Basemap(
                mapId = route.routeId,
                jpeg = body,
                width = PANEL_SIZE * SCALE,
                height = PANEL_SIZE * SCALE,
                south = south,
                west = west,
                north = north,
                east = east,
            )
        } catch (error: Exception) {
            Log.w(TAG, "the Static Maps request failed: ${error.message}")
            return null
        } finally {
            connection.disconnect()
        }
    }
}
