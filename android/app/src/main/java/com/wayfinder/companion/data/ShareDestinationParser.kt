package com.wayfinder.companion.data

import java.net.URLDecoder

/** Destination extracted from a Share (`ACTION_SEND`) or `geo:` Intent. */
sealed class ParsedDestination {
    data class Coordinates(
        val latitude: Double,
        val longitude: Double,
        val label: String?,
    ) : ParsedDestination()

    data class ShortUrl(
        val url: String,
        val fallbackLabel: String?,
    ) : ParsedDestination()

    data class Query(val text: String) : ParsedDestination()
}

/**
 * Extracts coordinates, short map links, or search queries from text/URIs
 * shared from Google Maps, Waze, or other navigation apps.
 *
 * Pure Kotlin: no Android imports.
 */
object ShareDestinationParser {

    private val BANG_COORDS_RE = Regex("""!3d(-?\d+\.\d+)!4d(-?\d+\.\d+)""")
    private val GEO_URI_RE = Regex("""(?i)geo:(-?\d+(?:\.\d+)?),(-?\d+(?:\.\d+)?)""")
    private val AT_COORDS_RE = Regex("""@(-?\d+\.\d+),(-?\d+\.\d+)""")
    private val SHORT_URL_RE = Regex("""https?://(?:maps\.app\.goo\.gl|goo\.gl/maps|g\.co)/\S+""")
    private val ANY_URL_RE = Regex("""https?://\S+""")
    private val PLACE_PATH_RE = Regex("""/maps/place/([^/?@]+)""")
    private val PARAM_RE = Regex("""[?&](ll|q|query|destination|daddr)=([^&#]+)""")
    private val BARE_COORDS_RE = Regex("""(-?\d{1,2}\.\d{3,})\s*,\s*(-?\d{1,3}\.\d{3,})""")

    fun parse(
        sharedText: String?,
        sharedSubject: String? = null,
        geoUri: String? = null,
    ): ParsedDestination? {
        val text = sharedText.orEmpty().trim()
        val subject = sharedSubject.orEmpty().trim().ifEmpty { null }
        val geo = geoUri.orEmpty().trim()
        val combined = listOf(geo, text).filter { it.isNotEmpty() }.joinToString("\n")
        if (combined.isEmpty() && subject == null) {
            return null
        }
        val labelHint = subject ?: extractLabelBeforeUrl(text)

        // 1. Exact Google Maps pin (!3d...!4d...)
        BANG_COORDS_RE.find(combined)?.let { m ->
            validCoords(m.groupValues[1], m.groupValues[2], labelHint)?.let { return it }
        }

        // 2. geo: URI
        GEO_URI_RE.find(combined)?.let { m ->
            val lat = m.groupValues[1].toDoubleOrNull()
            val lon = m.groupValues[2].toDoubleOrNull()
            if (lat != null && lon != null && isValidLatLon(lat, lon)) {
                if (lat != 0.0 || lon != 0.0) {
                    val geoLabel = extractQueryParam(combined)?.let(::urlDecode) ?: labelHint
                    return ParsedDestination.Coordinates(lat, lon, cleanLabel(geoLabel))
                }
                extractQueryParam(combined)?.let { rawQ ->
                    val decoded = urlDecode(rawQ).trim()
                    if (decoded.isNotEmpty()) {
                        parsePairString(decoded, labelHint)?.let { return it }
                        return ParsedDestination.Query(decoded)
                    }
                }
            }
        }

        // 3. Query params containing lat,lon (ll=, q=, query=, destination=, daddr=)
        val paramMatches = PARAM_RE.findAll(combined).toList()
        for (m in paramMatches) {
            val decoded = urlDecode(m.groupValues[2]).trim()
            parsePairString(decoded, labelHint)?.let { return it }
        }

        // 4. @lat,lon in URL
        AT_COORDS_RE.find(combined)?.let { m ->
            validCoords(m.groupValues[1], m.groupValues[2], labelHint)?.let { return it }
        }

        // 5. Short share link (maps.app.goo.gl, goo.gl/maps, g.co)
        SHORT_URL_RE.find(combined)?.let { m ->
            val cleanUrl = m.value.trimEnd('.', ',', ';', ')', '>')
            return ParsedDestination.ShortUrl(cleanUrl, cleanLabel(labelHint))
        }

        // 6. Text query in q= / query= / destination=
        for (m in paramMatches) {
            val key = m.groupValues[1]
            if (key == "q" || key == "query" || key == "destination" || key == "daddr") {
                val decoded = urlDecode(m.groupValues[2]).trim()
                if (decoded.isNotEmpty()) {
                    return ParsedDestination.Query(decoded)
                }
            }
        }

        // 7. /maps/place/<name>
        PLACE_PATH_RE.find(combined)?.let { m ->
            val decoded = urlDecode(m.groupValues[1]).replace('+', ' ').trim()
            if (decoded.isNotEmpty()) {
                return ParsedDestination.Query(decoded)
            }
        }

        // 8. Bare lat, lon anywhere in text
        BARE_COORDS_RE.find(combined)?.let { m ->
            validCoords(m.groupValues[1], m.groupValues[2], labelHint)?.let { return it }
        }

        // 9. Remaining non-URL text
        val remainder = ANY_URL_RE.replace(text, "").trim()
            .ifEmpty { subject.orEmpty() }
            .trim()
        return if (remainder.isNotEmpty()) ParsedDestination.Query(remainder) else null
    }

    private fun validCoords(latStr: String, lonStr: String, label: String?): ParsedDestination.Coordinates? {
        val lat = latStr.toDoubleOrNull() ?: return null
        val lon = lonStr.toDoubleOrNull() ?: return null
        return if (isValidLatLon(lat, lon)) {
            ParsedDestination.Coordinates(lat, lon, cleanLabel(label))
        } else {
            null
        }
    }

    private fun parsePairString(raw: String, label: String?): ParsedDestination.Coordinates? {
        // Accept "47.3769, 8.5417" or "47.3769,8.5417 (Place Name)"
        val match = BARE_COORDS_RE.find(raw) ?: return null
        val extractedLabel = raw.substringAfter('(', "").substringBefore(')').trim().ifEmpty { label }
        return validCoords(match.groupValues[1], match.groupValues[2], extractedLabel)
    }

    private fun extractQueryParam(text: String): String? {
        return PARAM_RE.findAll(text)
            .firstOrNull { it.groupValues[1] == "q" || it.groupValues[1] == "query" }
            ?.groupValues?.get(2)
    }

    private fun extractLabelBeforeUrl(text: String): String? {
        val lines = text.lines()
            .map { it.trim() }
            .filter { it.isNotEmpty() && !it.startsWith("http://") && !it.startsWith("https://") && !it.startsWith("geo:") }
        return lines.firstOrNull()?.let(::cleanLabel)
    }

    private fun cleanLabel(label: String?): String? {
        val trimmed = label.orEmpty().trim()
        return if (trimmed.isEmpty() || trimmed.startsWith("http")) null else trimmed
    }

    private fun isValidLatLon(lat: Double, lon: Double): Boolean =
        lat in -90.0..90.0 && lon in -180.0..180.0

    private fun urlDecode(value: String): String = try {
        URLDecoder.decode(value, "UTF-8")
    } catch (_: Exception) {
        value
    }
}
