package com.wayfinder.companion.data

import android.util.Log
import org.json.JSONObject
import java.io.BufferedReader
import java.net.HttpURLConnection
import java.net.URL
import java.net.URLEncoder

/** One speed camera from OpenStreetMap. */
data class SpeedCamera(
    val latitude: Double,
    val longitude: Double,
    /** The enforced limit, or 0 when the node carries no `maxspeed` tag. */
    val limitKmh: Int,
    /** Compass bearing the camera enforces, or -1 when the tag is absent. */
    val directionDeg: Int,
)

/**
 * Speed cameras from OpenStreetMap, through Overpass.
 *
 * The query box is built around a 0.01 degree cell (about 1.1 km), never the
 * exact fix: the server learns which cell the phone is in, not where it is.
 * The data is ODbL, so the app must credit OpenStreetMap contributors.
 *
 * No key and no account: Overpass is an open service.
 */
class OsmSpeedCameraClient {

    companion object {
        private const val TAG = "OsmCameras"
        const val CELL_DEG = 0.01
        const val BOX_DEG = 0.03
        private const val TIMEOUT_MS = 10_000
        private const val USER_AGENT = "wayfinder-companion/1.0 (trip-path hazard)"

        /** Tried in order; the main public instance is often unreachable. */
        val ENDPOINTS = listOf(
            "https://overpass.deflock.org/api/interpreter",
            "https://overpass-api.de/api/interpreter",
        )

        /** `maxspeed` is sometimes "50", sometimes "50 km/h" or "30 mph". */
        private val LIMIT_RE = Regex("\\d+")

        /**
         * The query box for a position, as [south, north, west, east].
         *
         * It is centred on the 0.01 degree cell the position falls in, never on
         * the position itself: the server learns which cell the phone is in,
         * not where it is. The caller caches by this box, so it has to be the
         * same box the query uses.
         */
        fun cellBox(latitude: Double, longitude: Double): DoubleArray {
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

    /** Blocking: call it from a worker thread. */
    fun fetch(latitude: Double, longitude: Double): List<SpeedCamera> {
        val box = cellBox(latitude, longitude)
        val query = "[out:json][timeout:25];" +
            "node[\"highway\"=\"speed_camera\"]" +
            "(${box[0]},${box[2]},${box[1]},${box[3]});out body;"
        val body = "data=" + URLEncoder.encode(query, "UTF-8")
        for (endpoint in ENDPOINTS) {
            try {
                return parse(post(endpoint, body))
            } catch (e: Exception) {
                Log.w(TAG, "$endpoint failed: ${e.message}")
            }
        }
        return emptyList()
    }

    private fun post(url: String, body: String): String {
        val connection = (URL(url).openConnection() as HttpURLConnection).apply {
            requestMethod = "POST"
            doOutput = true
            connectTimeout = TIMEOUT_MS
            readTimeout = TIMEOUT_MS
            setRequestProperty("Content-Type", "application/x-www-form-urlencoded")
            setRequestProperty("User-Agent", USER_AGENT)
        }
        try {
            connection.outputStream.use { it.write(body.toByteArray(Charsets.UTF_8)) }
            val code = connection.responseCode
            if (code !in 200..299) {
                val error = connection.errorStream?.bufferedReader()
                    ?.use(BufferedReader::readText)
                throw IllegalStateException("$url returned $code: ${error?.take(200)}")
            }
            return connection.inputStream.use { it.bufferedReader().readText() }
        } finally {
            connection.disconnect()
        }
    }

    private fun parse(json: String): List<SpeedCamera> {
        val elements = JSONObject(json).optJSONArray("elements") ?: return emptyList()
        val out = ArrayList<SpeedCamera>()
        for (i in 0 until elements.length()) {
            val node = elements.getJSONObject(i)
            val tags = node.optJSONObject("tags") ?: continue
            if (!node.has("lat") || !node.has("lon")) {
                continue
            }
            // A camera without a limit is still a camera: the watch says
            // "SPEED CAMERA" instead of "LIMIT n km/h" for it.
            val limit = LIMIT_RE.find(tags.optString("maxspeed"))?.value?.toIntOrNull() ?: 0
            out.add(
                SpeedCamera(
                    latitude = node.getDouble("lat"),
                    longitude = node.getDouble("lon"),
                    limitKmh = limit,
                    directionDeg = tags.optString("direction").toIntOrNull() ?: -1,
                ),
            )
        }
        return out
    }
}
