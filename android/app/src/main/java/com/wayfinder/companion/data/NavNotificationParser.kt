package com.wayfinder.companion.data

import com.wayfinder.tpath.Tpath
import kotlin.math.roundToInt

/**
 * Raw fields pulled from an Android ongoing notification.
 *
 * Pure Kotlin: no Android imports so this parser runs on a plain JVM in
 * `android/tools/BridgeCheck.kt`.
 */
data class RawNavNotification(
    val packageName: String,
    val isOngoing: Boolean,
    val title: String?,
    val text: String?,
    val subText: String?,
    val bigText: String?,
)

/** Parsed turn-by-turn state mirrored from an external navigation app. */
data class MirroredTurn(
    val sourcePackage: String,
    val maneuver: Int,
    val distanceM: Int,
    val street: String,
    val remainingM: Int?,
    val etaSeconds: Int?,
    val thenManeuver: Int? = null,
)

/**
 * Parses ongoing notifications posted by Google Maps, Waze, OsmAnd, Organic
 * Maps, HERE WeGo, and Sygic into a compact [MirroredTurn].
 */
object NavNotificationParser {

    val SUPPORTED_PACKAGES: Set<String> = setOf(
        "com.google.android.apps.maps",
        "com.waze",
        "net.osmand",
        "net.osmand.plus",
        "app.organicmaps",
        "com.here.app.maps",
        "com.sygic.aura",
    )

    private val NON_NAV_PHRASES = listOf(
        "downloading",
        "offline map",
        "location sharing",
        "updating",
        "descargando",
        "téléchargement",
        "wird heruntergeladen",
    )

    private val DISTANCE_RE = Regex(
        """(?i)(?<![a-z0-9])(\d+(?:[.,]\d+)?)\s*(km|mi|ft|yd|m)(?![a-z])""",
    )

    private val LEADING_DISTANCE_RE = Regex(
        """(?i)^\s*(?:in\s+|dans\s+|en\s+|fra\s+|em\s+|over\s+)?\d+(?:[.,]\d+)?\s*(?:km|mi|ft|yd|m)(?![a-z])\s*[-·•:,]?\s*""",
    )

    private val ETA_HM_RE = Regex(
        """(?i)(\d+)\s*(?:h|hr|hrs|std)\s*(\d+)\s*(?:min|m)(?![a-z])""",
    )

    private val ETA_H_ONLY_RE = Regex(
        """(?i)(\d+)\s*(?:h|hr|hrs|std)(?![a-z])""",
    )

    private val ETA_MIN_RE = Regex(
        """(?i)(\d+)\s*(?:min|mins|mn)(?![a-z])""",
    )

    private val SEPARATOR_RE = Regex("""\s*[·•|]\s*""")

    private val THEN_RE = Regex(
        """(?i)(?:\b(?:then|em\s+seguida|a\s+seguir|depois|danach|puis|luego|poi|daarna)\b)\s+(.+)$""",
    )

    fun parse(
        raw: RawNavNotification,
        iconFallbackManeuver: Int = Tpath.MAN_UNKNOWN,
    ): MirroredTurn? {
        if (raw.packageName !in SUPPORTED_PACKAGES || !raw.isOngoing) {
            return null
        }

        val title = raw.title.orEmpty().trim()
        val text = raw.text.orEmpty().trim()
        val subText = raw.subText.orEmpty().trim()
        val bigText = raw.bigText.orEmpty().trim()

        val combined = listOf(title, text, bigText, subText)
            .filter { it.isNotEmpty() }
            .joinToString(" ")
        if (combined.isEmpty()) {
            return null
        }

        val combinedLower = combined.lowercase()
        if (NON_NAV_PHRASES.any { combinedLower.contains(it) }) {
            return null
        }

        val primaryDistText = listOf(title, text, bigText)
            .filter { it.isNotEmpty() }
            .joinToString(" ")
        val distanceM = parseDistanceMeters(title)
            ?: parseDistanceMeters(text)
            ?: parseDistanceMeters(bigText)

        val (remainingM, etaSeconds) = parseSubTextSummary(subText)
        val fallbackEta = etaSeconds ?: parseEtaSeconds(primaryDistText)

        val textManeuver = classifyManeuver(primaryDistText)
        val hasSignal = distanceM != null ||
            textManeuver != Tpath.MAN_UNKNOWN ||
            remainingM != null ||
            fallbackEta != null
        if (!hasSignal) {
            return null
        }

        val maneuver = when {
            textManeuver != Tpath.MAN_UNKNOWN -> textManeuver
            iconFallbackManeuver != Tpath.MAN_UNKNOWN -> iconFallbackManeuver
            else -> Tpath.MAN_STRAIGHT
        }

        val street = extractStreet(title, text, bigText)

        val thenMatch = THEN_RE.find(primaryDistText)
        val thenManeuver = thenMatch?.groupValues?.get(1)?.let { tail ->
            val m = classifyManeuver(tail)
            if (m != Tpath.MAN_UNKNOWN) m else null
        }

        return MirroredTurn(
            sourcePackage = raw.packageName,
            maneuver = maneuver,
            distanceM = (distanceM ?: 0).coerceAtLeast(0),
            street = street,
            remainingM = remainingM,
            etaSeconds = fallbackEta,
            thenManeuver = thenManeuver,
        )
    }

    internal fun parseDistanceMeters(input: String): Int? {
        if (input.isEmpty()) return null
        val match = DISTANCE_RE.find(input) ?: return null
        val rawNumber = match.groupValues[1].replace(',', '.')
        val value = rawNumber.toDoubleOrNull() ?: return null
        val unit = match.groupValues[2].lowercase()
        val meters = when (unit) {
            "km" -> value * 1000.0
            "m" -> value
            "mi" -> value * 1609.344
            "ft" -> value * 0.3048
            "yd" -> value * 0.9144
            else -> return null
        }
        if (meters < 0.0) return null
        return meters.roundToInt()
    }

    private fun parseSubTextSummary(subText: String): Pair<Int?, Int?> {
        if (subText.isEmpty()) return null to null
        var remaining: Int? = null
        var eta: Int? = null
        val parts = SEPARATOR_RE.split(subText)
        for (part in parts) {
            val trimmed = part.trim()
            if (trimmed.isEmpty()) continue
            if (eta == null) {
                eta = parseEtaSeconds(trimmed)
            }
            if (remaining == null) {
                // Avoid treating "12 min" as a distance.
                remaining = parseDistanceMeters(trimmed)
            }
        }
        if (eta == null) eta = parseEtaSeconds(subText)
        if (remaining == null) remaining = parseDistanceMeters(subText)
        return remaining to eta
    }

    internal fun parseEtaSeconds(input: String): Int? {
        if (input.isEmpty()) return null
        ETA_HM_RE.find(input)?.let { m ->
            val h = m.groupValues[1].toIntOrNull() ?: return null
            val min = m.groupValues[2].toIntOrNull() ?: return null
            return h * 3600 + min * 60
        }
        ETA_MIN_RE.find(input)?.let { m ->
            val min = m.groupValues[1].toIntOrNull() ?: return null
            return min * 60
        }
        ETA_H_ONLY_RE.find(input)?.let { m ->
            val h = m.groupValues[1].toIntOrNull() ?: return null
            return h * 3600
        }
        return null
    }

    /**
     * Classify a maneuver from navigation instruction text across EN/DE/FR/ES/
     * IT/PT/NL keywords, ordered from most specific to most generic.
     */
    fun classifyManeuver(text: String): Int {
        if (text.isEmpty()) return Tpath.MAN_UNKNOWN
        val s = text.lowercase()

        // U-turn
        if (containsAny(s, "u-turn", "uturn", "make a u", "wenden", "demi-tour", "cambio de sentido", "inversione", "retorno", "keer om")) {
            return Tpath.MAN_UTURN
        }
        // Roundabout
        if (containsAny(s, "exit roundabout", "ausfahrt", "quitter le rond-point", "sortir du rond-point", "salir de la rotonda", "esci dalla rotonda", "saia da rotunda", "verlaat de rotonde")) {
            return Tpath.MAN_ROUNDABOUT_EXIT
        }
        if (containsAny(s, "roundabout", "rotary", "kreisverkehr", "rond-point", "rotonda", "glorieta", "rotunda", "rotatória", "rotonde")) {
            return Tpath.MAN_ROUNDABOUT_ENTER
        }
        // Sharp turns
        if (containsAny(s, "sharp left", "scharf links", "serré à gauche", "serre a gauche", "girar brusco a la izquierda", "cerrada a la izquierda", "svolta a sinistra stretta", "curva acentuada à esquerda", "scherp links")) {
            return Tpath.MAN_SHARP_LEFT
        }
        if (containsAny(s, "sharp right", "scharf rechts", "serré à droite", "serre a droite", "girar brusco a la derecha", "cerrada a la derecha", "svolta a destra stretta", "curva acentuada à direita", "scherp rechts")) {
            return Tpath.MAN_SHARP_RIGHT
        }
        // Slight turns
        if (containsAny(s, "slight left", "leicht links", "légèrement à gauche", "legerement a gauche", "ligeramente a la izquierda", "poco a la izquierda", "leggermente a sinistra", "ligeiramente à esquerda", "flauw links")) {
            return Tpath.MAN_SLIGHT_LEFT
        }
        if (containsAny(s, "slight right", "leicht rechts", "légèrement à droite", "legerement a droite", "ligeramente a la derecha", "poco a la derecha", "leggermente a destra", "ligeiramente à direita", "flauw rechts")) {
            return Tpath.MAN_SLIGHT_RIGHT
        }
        // Keep left / right
        if (containsAny(s, "keep left", "links halten", "restez à gauche", "serrer à gauche", "mantente a la izquierda", "mantenerse a la izquierda", "tieni la sinistra", "mantenha-se à esquerda", "links aanhouden")) {
            return Tpath.MAN_KEEP_LEFT
        }
        if (containsAny(s, "keep right", "rechts halten", "restez à droite", "serrer à droite", "mantente a la derecha", "mantenerse a la derecha", "tieni la destra", "mantenha-se à direita", "rechts aanhouden")) {
            return Tpath.MAN_KEEP_RIGHT
        }
        // Fork left / right
        if (containsAny(s, "fork left", "gabelung links", "bifurcation à gauche", "bifurcación izquierda", "bivio a sinistra", "bifurcação à esquerda", "splitsing links")) {
            return Tpath.MAN_FORK_LEFT
        }
        if (containsAny(s, "fork right", "gabelung rechts", "bifurcation à droite", "bifurcación derecha", "bivio a destra", "bifurcação à direita", "splitsing rechts")) {
            return Tpath.MAN_FORK_RIGHT
        }
        // Off-ramp / Exit
        if (containsAny(s, "take exit", "take the exit", "off-ramp", "off ramp", "exit ", "abfahrt", "ausfahren", "sortie", "salida", "uscita", "saída", "saida", "afrit")) {
            return Tpath.MAN_OFF_RAMP
        }
        // On-ramp
        if (containsAny(s, "on-ramp", "on ramp", "take the ramp", "auffahrt", "bretelle", "rampa", "svincolo", "oprit")) {
            return Tpath.MAN_ON_RAMP
        }
        // Merge
        if (containsAny(s, "merge", "einfädeln", "einordnen", "rejoindre", "incorpórate", "incorporarse", "immettiti", "entre na", "invoegen")) {
            return Tpath.MAN_MERGE
        }
        // Ferry
        if (containsAny(s, "ferry", "fähre", "bac", "transbordador", "traghetto", "balsa", "veerboot")) {
            return Tpath.MAN_FERRY
        }
        // Arrive
        if (containsAny(s, "arrive", "destination", "ziel erreicht", "vous êtes arrivé", "arrivé", "llegaste", "destino", "sei arrivato", "chegou", "bestemming")) {
            return Tpath.MAN_ARRIVE
        }
        // Standard left / right turns
        if (containsAny(s, "turn left", "links abbiegen", "tournez à gauche", "tourner à gauche", "tourner a gauche", "à gauche", "gira a la izquierda", "girar a la izquierda", "izquierda", "svolta a sinistra", "a sinistra", "vire à esquerda", "esquerda", "sla linksaf", "linksaf")) {
            return Tpath.MAN_TURN_LEFT
        }
        if (containsAny(s, "turn right", "rechts abbiegen", "tournez à droite", "tourner à droite", "tourner a droite", "à droite", "gira a la derecha", "girar a la derecha", "derecha", "svolta a destra", "a destra", "vire à direita", "direita", "sla rechtsaf", "rechtsaf")) {
            return Tpath.MAN_TURN_RIGHT
        }
        // Straight / continue
        if (containsAny(s, "straight", "continue", "head ", "geradeaus", "weiter", "tout droit", "continuer", "recto", "continúa", "continua", "dritto", "siga em frente", "rechtdoor", "ga verder")) {
            return Tpath.MAN_STRAIGHT
        }
        return Tpath.MAN_UNKNOWN
    }

    private fun extractStreet(title: String, text: String, bigText: String): String {
        val candidates = listOf(text, bigText, title)
        for (candidate in candidates) {
            if (candidate.isEmpty()) continue
            var cleaned = candidate.trim()
            cleaned = LEADING_DISTANCE_RE.replaceFirst(cleaned, "").trim()
            // Drop trailing ETA / arrival segments separated by bullets if present.
            val firstPart = SEPARATOR_RE.split(cleaned).firstOrNull()?.trim().orEmpty()
            if (firstPart.isNotEmpty()) {
                cleaned = firstPart
            }
            cleaned = cleaned.trim('-', ':', ',', '·', '•', ' ')
            if (cleaned.isNotEmpty() && !isPureDistanceOrEta(cleaned)) {
                return if (cleaned.length > 80) cleaned.substring(0, 80).trim() else cleaned
            }
        }
        return "Continue"
    }

    private fun isPureDistanceOrEta(s: String): Boolean {
        val stripped = DISTANCE_RE.replace(s, "")
        val strippedEta = ETA_HM_RE.replace(stripped, "")
        val strippedMin = ETA_MIN_RE.replace(strippedEta, "")
        val strippedHr = ETA_H_ONLY_RE.replace(strippedMin, "")
        return strippedHr.trim(' ', '·', '•', '-', ':', ',', '.').isEmpty()
    }

    private fun containsAny(haystack: String, vararg needles: String): Boolean {
        for (n in needles) {
            if (haystack.contains(n)) return true
        }
        return false
    }
}
