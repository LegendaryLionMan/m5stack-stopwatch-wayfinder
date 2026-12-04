package com.wayfinder.companion.data

import android.util.Log
import com.wayfinder.companion.model.LatLon
import com.wayfinder.companion.model.Route
import com.wayfinder.companion.model.RouteStep
import com.wayfinder.tpath.Tpath
import org.json.JSONArray
import org.json.JSONObject
import java.io.BufferedReader
import java.io.InputStreamReader
import java.net.HttpURLConnection
import java.net.URL

/**
 * The Google Routes API client.
 *
 * The Directions API entered Legacy status in October 2026 and cannot be
 * enabled for new Cloud projects, so this talks to
 * `directions/v2:computeRoutes` instead.
 *
 * The API key is only ever used here, on the phone. It never reaches the
 * watch.
 */
class GoogleRoutesClient(private val apiKey: String) {

    companion object {
        private const val TAG = "RoutesClient"
        const val ENDPOINT = "https://routes.googleapis.com/directions/v2:computeRoutes"

        /**
         * The field mask is required by the Routes API. A wildcard is
         * discouraged by Google, so every field is listed explicitly.
         */
        val FIELD_MASK = listOf(
            "routes.distanceMeters",
            "routes.duration",
            "routes.polyline.encodedPolyline",
            "routes.viewport",
            "routes.legs.steps.navigationInstruction",
            "routes.legs.steps.startLocation",
            "routes.legs.steps.endLocation",
            "routes.legs.steps.distanceMeters",
        ).joinToString(",")
    }

    /** Fetch a driving route. Blocking: call it from a worker thread. */
    fun fetchRoute(
        origin: LatLon,
        destination: LatLon,
        trafficAware: Boolean = true,
    ): Route {
        val body = JSONObject().apply {
            put(
                "origin",
                JSONObject().put(
                    "location",
                    JSONObject()
                        .put("latitude", origin.latitude)
                        .put("longitude", origin.longitude),
                ),
            )
            put(
                "destination",
                JSONObject().apply {
                    put(
                        "location",
                        JSONObject()
                            .put("latitude", destination.latitude)
                            .put("longitude", destination.longitude),
                    )
                },
            )
            put("travelMode", "DRIVE")
            put(
                "routingPreference",
                if (trafficAware) "TRAFFIC_AWARE" else "TRAFFIC_UNAWARE_OPTIMAL",
            )
            put("polylineQuality", "HIGH_QUALITY")
            put("polylineEncoding", "ENCODED_POLYLINE")
            put("languageCode", "en-US")
            put("units", "METRIC")
        }

        val json = post(ENDPOINT, body.toString())
        return parse(json)
    }

    private fun post(url: String, body: String): String {
        val connection = (URL(url).openConnection() as HttpURLConnection).apply {
            requestMethod = "POST"
            doOutput = true
            connectTimeout = 15_000
            readTimeout = 30_000
            setRequestProperty("Content-Type", "application/json")
            setRequestProperty("X-Goog-Api-Key", apiKey)
            setRequestProperty("X-Goog-FieldMask", FIELD_MASK)
        }
        try {
            connection.outputStream.use { it.write(body.toByteArray(Charsets.UTF_8)) }
            val code = connection.responseCode
            if (code !in 200..299) {
                val error = connection.errorStream?.bufferedReader()?.use(BufferedReader::readText)
                throw IllegalStateException("Routes API returned $code: ${error?.take(400)}")
            }
            return connection.inputStream.use { it.bufferedReader().readText() }
        } finally {
            connection.disconnect()
        }
    }

    private fun parse(json: String): Route {
        val root = JSONObject(json)
        val routes = root.optJSONArray("routes")
        if (routes == null || routes.length() == 0) {
            throw IllegalStateException("the Routes API returned no route")
        }
        val route = routes.getJSONObject(0)

        val polyline = route.optJSONObject("polyline")?.optString("encodedPolyline")
            ?: throw IllegalStateException("the route has no polyline")

        val steps = ArrayList<RouteStep>()
        var stepIndex = 0
        val legs = route.optJSONArray("legs")
        if (legs != null) {
            for (i in 0 until legs.length()) {
                val legSteps = legs.getJSONObject(i).optJSONArray("steps") ?: continue
                for (j in 0 until legSteps.length()) {
                    val step = legSteps.getJSONObject(j)
                    val nav = step.optJSONObject("navigationInstruction")
                    val maneuverName = nav?.optString("maneuver").orEmpty()
                    val instruction = nav?.optString("instructions").orEmpty()
                    val location = step.optJSONObject("startLocation")?.optJSONObject("latLng")
                    val lat = location?.optDouble("latitude", 0.0) ?: 0.0
                    val lon = location?.optDouble("longitude", 0.0) ?: 0.0
                    steps.add(
                        RouteStep(
                            index = stepIndex++,
                            maneuver = Tpath.maneuverFromGoogle(maneuverName),
                            latitude = lat,
                            longitude = lon,
                            text = instruction.ifEmpty { maneuverName },
                        ),
                    )
                }
            }
        }

        // routes.viewport is the projection contract: the watch uses these
        // bounds to place the marker on the rendered basemap.
        val viewport = route.optJSONObject("viewport")
        val low = viewport?.optJSONObject("low")?.optJSONObject("latLng")
        val high = viewport?.optJSONObject("high")?.optJSONObject("latLng")
        val south = low?.optDouble("latitude", Double.MIN_VALUE) ?: Double.MIN_VALUE
        val west = low?.optDouble("longitude", Double.MAX_VALUE) ?: Double.MAX_VALUE
        val north = high?.optDouble("latitude", Double.MAX_VALUE) ?: Double.MAX_VALUE
        val east = high?.optDouble("longitude", Double.MIN_VALUE) ?: Double.MIN_VALUE

        val durationText = route.optString("duration", "0s")
        val duration = durationText.removeSuffix("s").toIntOrNull() ?: 0

        Log.i(TAG, "route: ${route.optInt("distanceMeters")} m, $duration s, ${steps.size} steps")

        return Route(
            routeId = 1,
            polyline = polyline,
            pointCount = countPolylinePoints(polyline),
            distanceM = route.optInt("distanceMeters", 0),
            durationS = duration,
            steps = steps,
            south = south,
            west = west,
            north = north,
            east = east,
            // Google bakes the route into the Static Maps image, so the watch
            // does not need to draw the geometry itself.
            geometryOnly = false,
            noBasemap = false,
        )
    }

    private fun countPolylinePoints(polyline: String): Int {
        val decoded = com.wayfinder.tpath.TpathCodec.decodePolyline(polyline) ?: return 0
        return decoded.size / 2
    }
}
