package com.wayfinder.companion.data

import android.util.Log
import com.wayfinder.companion.model.LatLon
import com.wayfinder.companion.model.Route
import com.wayfinder.companion.model.RouteStep
import com.wayfinder.tpath.TpathCodec
import org.json.JSONObject
import java.net.HttpURLConnection
import java.net.URL

/**
 * Keyless driving router backed by the public OSRM demo server.
 *
 * Used automatically when no Google Maps API key is configured. Note that
 * OSRM expects `lon,lat` order in the request path.
 */
class OsrmRoutesClient {

    companion object {
        private const val TAG = "OsrmRoutesClient"
        private const val BASE_URL = "https://router.project-osrm.org/route/v1/driving"
    }

    /** Fetch a driving route. Blocking: call from a worker thread. */
    fun fetchRoute(origin: LatLon, destination: LatLon, routeId: Int): Route {
        val url = "$BASE_URL/${origin.longitude},${origin.latitude};" +
            "${destination.longitude},${destination.latitude}" +
            "?overview=full&geometries=polyline&steps=true"

        val conn = (URL(url).openConnection() as HttpURLConnection).apply {
            requestMethod = "GET"
            connectTimeout = 15_000
            readTimeout = 25_000
            setRequestProperty("User-Agent", "M5StackWayfinderCompanion/1.0")
        }
        val body = try {
            val code = conn.responseCode
            if (code !in 200..299) {
                val err = conn.errorStream?.bufferedReader()?.use { it.readText() }
                throw IllegalStateException("OSRM returned $code: ${err?.take(200)}")
            }
            conn.inputStream.use { it.bufferedReader().readText() }
        } finally {
            conn.disconnect()
        }
        return parse(body, routeId)
    }

    private fun parse(json: String, routeId: Int): Route {
        val root = JSONObject(json)
        if (root.optString("code") != "Ok") {
            throw IllegalStateException("OSRM status: ${root.optString("code")}")
        }
        val routes = root.optJSONArray("routes")
            ?: throw IllegalStateException("OSRM returned no routes")
        if (routes.length() == 0) {
            throw IllegalStateException("OSRM returned an empty route list")
        }
        val r = routes.getJSONObject(0)
        val polyline = r.optString("geometry")
        if (polyline.isEmpty()) {
            throw IllegalStateException("OSRM route has no polyline")
        }
        val decoded = TpathCodec.decodePolyline(polyline)
            ?: throw IllegalStateException("OSRM polyline could not be decoded")
        if (decoded.size < 4) {
            throw IllegalStateException("OSRM polyline has too few points")
        }

        var south = Double.POSITIVE_INFINITY
        var north = Double.NEGATIVE_INFINITY
        var west = Double.POSITIVE_INFINITY
        var east = Double.NEGATIVE_INFINITY
        for (i in decoded.indices step 2) {
            val lat = decoded[i]
            val lon = decoded[i + 1]
            if (lat < south) south = lat
            if (lat > north) north = lat
            if (lon < west) west = lon
            if (lon > east) east = lon
        }

        val steps = ArrayList<RouteStep>()
        var stepIndex = 0
        val legs = r.optJSONArray("legs")
        if (legs != null) {
            for (i in 0 until legs.length()) {
                val legSteps = legs.getJSONObject(i).optJSONArray("steps") ?: continue
                for (j in 0 until legSteps.length()) {
                    val step = legSteps.getJSONObject(j)
                    val maneuverObj = step.optJSONObject("maneuver")
                    val type = maneuverObj?.optString("type").orEmpty()
                    val modifier = maneuverObj?.optString("modifier").orEmpty()
                    val loc = maneuverObj?.optJSONArray("location")
                    val lon = loc?.optDouble(0, 0.0) ?: 0.0
                    val lat = loc?.optDouble(1, 0.0) ?: 0.0
                    val name = step.optString("name").orEmpty()
                    val ref = step.optString("ref").orEmpty()
                    steps.add(
                        RouteStep(
                            index = stepIndex++,
                            maneuver = OsrmManeuverMapper.mapManeuver(type, modifier),
                            latitude = lat,
                            longitude = lon,
                            text = OsrmManeuverMapper.formatInstruction(type, modifier, name, ref),
                        ),
                    )
                }
            }
        }

        val distM = r.optDouble("distance", 0.0).toInt()
        val durS = r.optDouble("duration", 0.0).toInt()
        Log.i(TAG, "route $routeId: $distM m, $durS s, ${decoded.size / 2} pts, ${steps.size} steps")

        return Route(
            routeId = routeId,
            polyline = polyline,
            pointCount = decoded.size / 2,
            distanceM = distM,
            durationS = durS,
            steps = steps,
            south = south,
            west = west,
            north = north,
            east = east,
            geometryOnly = true,
            noBasemap = false,
        )
    }
}
