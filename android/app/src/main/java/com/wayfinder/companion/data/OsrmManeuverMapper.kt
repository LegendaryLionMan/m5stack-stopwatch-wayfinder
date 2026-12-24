package com.wayfinder.companion.data

import com.wayfinder.tpath.Tpath

/**
 * Maps OSRM step `type` + `modifier` pairs onto TPATH maneuver codes and
 * short rider-friendly instructions.
 *
 * Pure Kotlin: no Android imports.
 */
object OsrmManeuverMapper {

    fun mapManeuver(type: String, modifier: String): Int {
        val t = type.trim().lowercase()
        val m = modifier.trim().lowercase()

        return when (t) {
            "depart" -> Tpath.MAN_DEPART
            "arrive" -> Tpath.MAN_ARRIVE
            "merge" -> Tpath.MAN_MERGE
            "on ramp" -> Tpath.MAN_ON_RAMP
            "off ramp" -> Tpath.MAN_OFF_RAMP
            "fork" -> when (m) {
                "left", "slight left", "sharp left" -> Tpath.MAN_FORK_LEFT
                "right", "slight right", "sharp right" -> Tpath.MAN_FORK_RIGHT
                else -> Tpath.MAN_CONTINUE
            }
            "roundabout", "rotary", "roundabout turn" -> Tpath.MAN_ROUNDABOUT_ENTER
            "exit roundabout", "exit rotary" -> Tpath.MAN_ROUNDABOUT_EXIT
            "new name" -> Tpath.MAN_CONTINUE
            "continue" -> when (m) {
                "uturn" -> Tpath.MAN_UTURN
                "sharp left" -> Tpath.MAN_SHARP_LEFT
                "sharp right" -> Tpath.MAN_SHARP_RIGHT
                "slight left" -> Tpath.MAN_SLIGHT_LEFT
                "slight right" -> Tpath.MAN_SLIGHT_RIGHT
                "left" -> Tpath.MAN_KEEP_LEFT
                "right" -> Tpath.MAN_KEEP_RIGHT
                else -> Tpath.MAN_STRAIGHT
            }
            "turn", "end of road" -> modifierToTurn(m)
            else -> if (m.isNotEmpty()) modifierToTurn(m) else Tpath.MAN_UNKNOWN
        }
    }

    private fun modifierToTurn(m: String): Int = when (m) {
        "uturn" -> Tpath.MAN_UTURN
        "sharp left" -> Tpath.MAN_SHARP_LEFT
        "sharp right" -> Tpath.MAN_SHARP_RIGHT
        "slight left" -> Tpath.MAN_SLIGHT_LEFT
        "slight right" -> Tpath.MAN_SLIGHT_RIGHT
        "left" -> Tpath.MAN_TURN_LEFT
        "right" -> Tpath.MAN_TURN_RIGHT
        "straight" -> Tpath.MAN_STRAIGHT
        else -> Tpath.MAN_CONTINUE
    }

    /** Concise street label suitable for the watch turn card. */
    fun formatInstruction(
        type: String,
        modifier: String,
        roadName: String,
        ref: String,
    ): String {
        val cleanName = roadName.trim()
        if (cleanName.isNotEmpty()) return cleanName
        val cleanRef = ref.trim()
        if (cleanRef.isNotEmpty()) return cleanRef

        val t = type.trim().lowercase()
        val m = modifier.trim().lowercase()
        return when (t) {
            "depart" -> "Depart"
            "arrive" -> "Arrive"
            "roundabout", "rotary", "roundabout turn" -> "Roundabout"
            "exit roundabout", "exit rotary" -> "Exit roundabout"
            "merge" -> "Merge"
            "on ramp" -> "On ramp"
            "off ramp" -> "Off ramp"
            "fork" -> if (m.contains("left")) "Fork left" else if (m.contains("right")) "Fork right" else "Fork"
            else -> when (m) {
                "uturn" -> "U-turn"
                "sharp left" -> "Sharp left"
                "sharp right" -> "Sharp right"
                "slight left" -> "Slight left"
                "slight right" -> "Slight right"
                "left" -> "Turn left"
                "right" -> "Turn right"
                "straight" -> "Straight"
                else -> "Continue"
            }
        }
    }
}
