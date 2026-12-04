package com.wayfinder.tpath

/**
 * The TPATH/1 wire constants.
 *
 * This file mirrors `include/trip_path_protocol.h` byte for byte. The
 * repository's `tools/check_kotlin_vectors.py` compares the two, so the
 * Android app and the watch cannot drift apart.
 *
 * Pure Kotlin on purpose: no Android imports, so this file (and TpathCodec)
 * can be compiled and tested on a plain JVM.
 */
object Tpath {

    // ---------------------------------------------------------------- frame
    const val PROTO_VERSION = 1
    const val MAGIC = 0xA5
    const val FRAME_HEADER_SIZE = 8
    const val MAX_FRAME = 512
    const val MAX_PAYLOAD = MAX_FRAME - FRAME_HEADER_SIZE
    const val MAX_TEXT = 120
    const val MAX_CHUNK_PAYLOAD = 500

    const val FLAG_ACK_REQUIRED = 0x01
    const val FLAG_FRAGMENT = 0x02
    const val FLAG_URGENT = 0x04

    // ------------------------------------------------------- message types
    const val MSG_HELLO = 0x01
    const val MSG_SET_VIEW = 0x02
    const val MSG_ROUTE_CLEAR = 0x03
    const val MSG_PING = 0x04
    const val MSG_SET_OPTIONS = 0x05

    const val MSG_ROUTE_META = 0x10
    const val MSG_POLYLINE_CHUNK = 0x11
    const val MSG_STEP = 0x12
    const val MSG_FIX = 0x13
    const val MSG_BASEMAP_BEGIN = 0x14
    const val MSG_BASEMAP_CHUNK = 0x15
    const val MSG_BASEMAP_END = 0x16
    const val MSG_HAZARD = 0x17

    const val MSG_HELLO_ACK = 0x80
    const val MSG_ROUTE_READY = 0x81
    const val MSG_BASEMAP_READY = 0x82
    const val MSG_ACK = 0x83
    const val MSG_CREDIT = 0x84
    const val MSG_REQUEST = 0x85
    const val MSG_UI_EVENT = 0x86
    const val MSG_STATE = 0x87
    const val MSG_ERROR = 0x88
    const val MSG_PONG = 0x89

    fun isWatchToPhone(type: Int): Boolean = type >= 0x80

    // ---------------------------------------------------------- hazard kinds
    const val HAZARD_NONE = 0x00
    const val HAZARD_SPEED_CAMERA = 0x01

    // ------------------------------------------------------------- GATT
    const val SERVICE_UUID = "9C7A0001-1E4D-4B8A-9F35-6C0E2A8D5B71"
    const val CHAR_CTRL_UUID = "9C7A0002-1E4D-4B8A-9F35-6C0E2A8D5B71"
    const val CHAR_DATA_UUID = "9C7A0003-1E4D-4B8A-9F35-6C0E2A8D5B71"
    const val CHAR_EVENT_UUID = "9C7A0004-1E4D-4B8A-9F35-6C0E2A8D5B71"
    const val CHAR_STATUS_UUID = "9C7A0005-1E4D-4B8A-9F35-6C0E2A8D5B71"

    // --------------------------------------------------------- capabilities
    const val PHONE_CAP_STATIC_MAPS = 0x01
    const val PHONE_CAP_ROUTES_API = 0x02
    const val PHONE_CAP_OSRM_FALLBACK = 0x04
    const val PHONE_CAP_MAPS_SDK = 0x08

    // -------------------------------------------------------- route flags
    const val ROUTE_FLAG_HAS_STEPS = 0x01
    const val ROUTE_FLAG_TRAFFIC_AWARE = 0x02
    const val ROUTE_FLAG_GEOMETRY_ONLY = 0x04
    const val ROUTE_FLAG_NO_BASEMAP = 0x08

    // ---------------------------------------------------------- fix flags
    const val FIX_VALID = 0x01
    const val FIX_HAS_BEARING = 0x02
    const val FIX_IS_MOVING = 0x04

    // --------------------------------------------------------- step flags
    const val STEP_HAS_TEXT = 0x01

    // ------------------------------------------------------- view modes
    const val VIEW_NORTH_UP = 0
    const val VIEW_HEADING_UP = 1
    const val VIEW_FOLLOW = 2

    // ----------------------------------------------------- option flags
    const val OPT_METRIC = 0x01
    const val OPT_VOICE = 0x02
    const val OPT_AUTO_REFRESH = 0x04
    const val OPT_HAPTIC = 0x08
    const val OPT_OFFROUTE_ALERT = 0x10

    // --------------------------------------------------- manoeuvre codes
    const val MAN_UNKNOWN = 0x00
    const val MAN_DEPART = 0x01
    const val MAN_ARRIVE = 0x02
    const val MAN_STRAIGHT = 0x03
    const val MAN_TURN_LEFT = 0x04
    const val MAN_TURN_RIGHT = 0x05
    const val MAN_SLIGHT_LEFT = 0x06
    const val MAN_SLIGHT_RIGHT = 0x07
    const val MAN_SHARP_LEFT = 0x08
    const val MAN_SHARP_RIGHT = 0x09
    const val MAN_UTURN = 0x0A
    const val MAN_ROUNDABOUT_ENTER = 0x0B
    const val MAN_ROUNDABOUT_EXIT = 0x0C
    const val MAN_MERGE = 0x0D
    const val MAN_FORK_LEFT = 0x0E
    const val MAN_FORK_RIGHT = 0x0F
    const val MAN_ON_RAMP = 0x10
    const val MAN_OFF_RAMP = 0x11
    const val MAN_FERRY = 0x12
    const val MAN_KEEP_LEFT = 0x13
    const val MAN_KEEP_RIGHT = 0x14
    const val MAN_CONTINUE = 0x15

    /**
     * Map Google's Routes API manoeuvre enum onto the TPATH table.
     *
     * The watch never parses Google's enums; the phone translates once, here.
     * The returned value is a `MAN_*` constant, or `MAN_UNKNOWN`.
     */
    fun maneuverFromGoogle(googleManeuver: String): Int = when {
        googleManeuver.isEmpty() -> MAN_UNKNOWN
        googleManeuver == "DEPART" -> MAN_DEPART
        googleManeuver == "ARRIVE" -> MAN_ARRIVE
        googleManeuver == "STRAIGHT" -> MAN_STRAIGHT
        googleManeuver == "TURN_LEFT" -> MAN_TURN_LEFT
        googleManeuver == "TURN_RIGHT" -> MAN_TURN_RIGHT
        googleManeuver == "TURN_SLIGHT_LEFT" -> MAN_SLIGHT_LEFT
        googleManeuver == "TURN_SLIGHT_RIGHT" -> MAN_SLIGHT_RIGHT
        googleManeuver == "TURN_SHARP_LEFT" -> MAN_SHARP_LEFT
        googleManeuver == "TURN_SHARP_RIGHT" -> MAN_SHARP_RIGHT
        googleManeuver == "TURN_U" -> MAN_UTURN
        googleManeuver == "ROUNDABOUT_ENTER" -> MAN_ROUNDABOUT_ENTER
        googleManeuver == "ROUNDABOUT_EXIT" -> MAN_ROUNDABOUT_EXIT
        googleManeuver == "MERGE" -> MAN_MERGE
        googleManeuver == "FORK_LEFT" -> MAN_FORK_LEFT
        googleManeuver == "FORK_RIGHT" -> MAN_FORK_RIGHT
        googleManeuver == "ON_RAMP" -> MAN_ON_RAMP
        googleManeuver == "OFF_RAMP" -> MAN_OFF_RAMP
        googleManeuver == "FERRY" -> MAN_FERRY
        googleManeuver == "KEEP_LEFT" -> MAN_KEEP_LEFT
        googleManeuver == "KEEP_RIGHT" -> MAN_KEEP_RIGHT
        googleManeuver == "CONTINUE" -> MAN_CONTINUE
        else -> MAN_UNKNOWN
    }
}
