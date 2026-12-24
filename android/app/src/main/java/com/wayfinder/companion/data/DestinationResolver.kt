package com.wayfinder.companion.data

import android.content.Context
import android.location.Address
import android.location.Geocoder
import android.os.Build
import android.util.Log
import com.wayfinder.companion.model.LatLon
import org.json.JSONArray
import java.net.HttpURLConnection
import java.net.URL
import java.net.URLEncoder
import java.util.Locale
import java.util.concurrent.CountDownLatch
import java.util.concurrent.TimeUnit

data class ResolvedDestination(
    val location: LatLon,
    val label: String,
)

/**
 * Resolves a [ParsedDestination] (coordinates, Google Maps short link, or text
 * query) into exact WGS84 coordinates.
 *
 * Blocking: call from a worker thread.
 */
class DestinationResolver(private val context: Context) {

    companion object {
        private const val TAG = "DestinationResolver"
        private const val MAX_REDIRECTS = 5
        private const val TIMEOUT_MS = 8_000
    }

    fun resolve(parsed: ParsedDestination, depth: Int = 0): ResolvedDestination? {
        if (depth > 2) return null
        return when (parsed) {
            is ParsedDestination.Coordinates -> {
                val label = parsed.label ?: "%.5f, %.5f".format(Locale.US, parsed.latitude, parsed.longitude)
                ResolvedDestination(LatLon(parsed.latitude, parsed.longitude), label)
            }

            is ParsedDestination.ShortUrl -> {
                val finalUrl = followRedirects(parsed.url)
                if (finalUrl != null && finalUrl != parsed.url) {
                    val reparsed = ShareDestinationParser.parse(finalUrl, parsed.fallbackLabel, null)
                    if (reparsed != null && reparsed !is ParsedDestination.ShortUrl) {
                        resolve(reparsed, depth + 1)?.let { return it }
                    }
                }
                parsed.fallbackLabel?.let { geocode(it) }
            }

            is ParsedDestination.Query -> geocode(parsed.text)
        }
    }

    private fun followRedirects(startUrl: String): String? {
        var current = startUrl
        repeat(MAX_REDIRECTS) {
            var conn: HttpURLConnection? = null
            try {
                conn = (URL(current).openConnection() as HttpURLConnection).apply {
                    instanceFollowRedirects = false
                    requestMethod = "GET"
                    connectTimeout = TIMEOUT_MS
                    readTimeout = TIMEOUT_MS
                    setRequestProperty("User-Agent", "Mozilla/5.0")
                }
                val code = conn.responseCode
                if (code in setOf(301, 302, 303, 307, 308)) {
                    val loc = conn.getHeaderField("Location") ?: return current
                    current = URL(URL(current), loc).toString()
                    // Stop early if the redirect URL already contains coordinates.
                    if (current.contains("!3d") || current.contains("@")) {
                        return current
                    }
                } else {
                    return current
                }
            } catch (error: Exception) {
                Log.w(TAG, "redirect failed for $current: ${error.message}")
                return null
            } finally {
                conn?.disconnect()
            }
        }
        return current
    }

    private fun geocode(query: String): ResolvedDestination? {
        val clean = query.trim()
        if (clean.isEmpty()) return null
        geocodePlatform(clean)?.let { return it }
        return geocodeNominatim(clean)
    }

    private fun geocodePlatform(query: String): ResolvedDestination? {
        if (!Geocoder.isPresent()) return null
        return try {
            val geocoder = Geocoder(context, Locale.getDefault())
            val address: Address? = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
                var found: Address? = null
                val latch = CountDownLatch(1)
                geocoder.getFromLocationName(query, 1) { list ->
                    found = list.firstOrNull()
                    latch.countDown()
                }
                latch.await(5, TimeUnit.SECONDS)
                found
            } else {
                @Suppress("DEPRECATION")
                geocoder.getFromLocationName(query, 1)?.firstOrNull()
            }
            if (address != null && address.hasLatitude() && address.hasLongitude()) {
                val label = address.featureName ?: address.getAddressLine(0) ?: query
                ResolvedDestination(LatLon(address.latitude, address.longitude), label)
            } else {
                null
            }
        } catch (error: Exception) {
            Log.w(TAG, "platform geocoder failed: ${error.message}")
            null
        }
    }

    private fun geocodeNominatim(query: String): ResolvedDestination? {
        var conn: HttpURLConnection? = null
        return try {
            val encoded = URLEncoder.encode(query, "UTF-8")
            val url = "https://nominatim.openstreetmap.org/search?format=json&limit=1&q=$encoded"
            conn = (URL(url).openConnection() as HttpURLConnection).apply {
                requestMethod = "GET"
                connectTimeout = TIMEOUT_MS
                readTimeout = TIMEOUT_MS
                setRequestProperty("User-Agent", "M5StackWayfinderCompanion/1.0")
            }
            if (conn.responseCode !in 200..299) {
                return null
            }
            val body = conn.inputStream.use { it.bufferedReader().readText() }
            val arr = JSONArray(body)
            if (arr.length() == 0) return null
            val first = arr.getJSONObject(0)
            val lat = first.getString("lat").toDoubleOrNull() ?: return null
            val lon = first.getString("lon").toDoubleOrNull() ?: return null
            val label = first.optString("name").ifEmpty {
                first.optString("display_name").substringBefore(',').ifEmpty { query }
            }
            ResolvedDestination(LatLon(lat, lon), label)
        } catch (error: Exception) {
            Log.w(TAG, "Nominatim geocoder failed: ${error.message}")
            null
        } finally {
            conn?.disconnect()
        }
    }
}
