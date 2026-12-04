// trip_path_protocol.h — TPATH/1 wire format (normative reference)
//
// Trip-path navigation link between an Android companion app and an
// M5Stack StopWatch (ESP32-S3R8, CO5300 round AMOLED).
//
// This header is the single source of truth for the byte layout described in
// ../BLE_PROTOCOL.md. Both documents and ../tools/gen_test_vectors.py are
// generated from / kept in sync with the definitions below.
//
// Conventions
//   * All multi-byte integers are LITTLE-ENDIAN.
//   * All strings are UTF-8, length-prefixed, NOT NUL-terminated.
//   * All offsets in this header are relative to the start of the payload
//     unless the field is explicitly documented as a frame offset.
//   * Coordinates use "E7" fixed point: degrees x 1e7, signed 32-bit.
//
// SPDX-License-Identifier: MIT

#ifndef TRIP_PATH_PROTOCOL_H_
#define TRIP_PATH_PROTOCOL_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#if defined(__cplusplus)
#define TPATH_STATIC_ASSERT(cond, msg) static_assert(cond, msg)
#else
#define TPATH_STATIC_ASSERT(cond, msg) _Static_assert(cond, msg)
#endif

#ifdef __cplusplus
extern "C" {
#endif

// ---------------------------------------------------------------------------
// Identity
// ---------------------------------------------------------------------------

#define TPATH_PROTO_VERSION        1
#define TPATH_MAGIC                0xA5u
#define TPATH_FRAME_HEADER_SIZE    8u
#define TPATH_MAX_FRAME            512u   /* whole frame on the wire, incl. header */
#define TPATH_MAX_PAYLOAD          (TPATH_MAX_FRAME - TPATH_FRAME_HEADER_SIZE)
#define TPATH_MAX_TEXT             120u   /* bytes, UTF-8 */
#define TPATH_MAX_CHUNK_PAYLOAD    500u   /* bytes of object data per DATA frame */

#define TPATH_SERVICE_UUID         "9C7A0001-1E4D-4B8A-9F35-6C0E2A8D5B71"
#define TPATH_CHAR_CTRL_UUID       "9C7A0002-1E4D-4B8A-9F35-6C0E2A8D5B71"
#define TPATH_CHAR_DATA_UUID       "9C7A0003-1E4D-4B8A-9F35-6C0E2A8D5B71"
#define TPATH_CHAR_EVENT_UUID      "9C7A0004-1E4D-4B8A-9F35-6C0E2A8D5B71"
#define TPATH_CHAR_STATUS_UUID     "9C7A0005-1E4D-4B8A-9F35-6C0E2A8D5B71"

// ---------------------------------------------------------------------------
// Frame header
// ---------------------------------------------------------------------------

#define TPATH_FLAG_ACK_REQUIRED    0x01u  /* sender wants an ACK frame back   */
#define TPATH_FLAG_FRAGMENT        0x02u  /* part of a multi-frame object     */
#define TPATH_FLAG_URGENT          0x04u  /* bypass the credit window         */

typedef struct {
    uint8_t  magic;     /* TPATH_MAGIC                                      */
    uint8_t  version;   /* TPATH_PROTO_VERSION                              */
    uint8_t  type;      /* tpath_msg_type                                   */
    uint8_t  flags;     /* TPATH_FLAG_*                                     */
    uint16_t seq;       /* per-direction sequence, wraps at 0xFFFF          */
    uint16_t length;    /* payload byte count, <= TPATH_MAX_PAYLOAD         */
} __attribute__((packed)) tpath_header_t;

#define TPATH_HEADER_WIRE_SIZE 8u
TPATH_STATIC_ASSERT(sizeof(tpath_header_t) == TPATH_HEADER_WIRE_SIZE,
                    "tpath_header_t must be exactly 8 bytes");

// ---------------------------------------------------------------------------
// Message types
//
//   0x01..0x7F : phone -> watch (written to CTRL or DATA characteristic)
//   0x80..0xFF : watch -> phone (notified on the EVENT characteristic)
// ---------------------------------------------------------------------------

typedef enum {
    // phone -> watch, CTRL characteristic
    TPATH_MSG_HELLO           = 0x01,
    TPATH_MSG_SET_VIEW        = 0x02,
    TPATH_MSG_ROUTE_CLEAR     = 0x03,
    TPATH_MSG_PING            = 0x04,
    TPATH_MSG_SET_OPTIONS     = 0x05,

    // phone -> watch, DATA characteristic
    TPATH_MSG_ROUTE_META      = 0x10,
    TPATH_MSG_POLYLINE_CHUNK  = 0x11,
    TPATH_MSG_STEP            = 0x12,
    TPATH_MSG_FIX             = 0x13,
    TPATH_MSG_BASEMAP_BEGIN   = 0x14,
    TPATH_MSG_BASEMAP_CHUNK   = 0x15,
    TPATH_MSG_BASEMAP_END     = 0x16,
    TPATH_MSG_HAZARD          = 0x17,

    // watch -> phone, EVENT characteristic
    TPATH_MSG_HELLO_ACK       = 0x80,
    TPATH_MSG_ROUTE_READY     = 0x81,
    TPATH_MSG_BASEMAP_READY   = 0x82,
    TPATH_MSG_ACK             = 0x83,
    TPATH_MSG_CREDIT          = 0x84,
    TPATH_MSG_REQUEST         = 0x85,
    TPATH_MSG_UI_EVENT        = 0x86,
    TPATH_MSG_STATE           = 0x87,
    TPATH_MSG_ERROR           = 0x88,
    TPATH_MSG_PONG            = 0x89,
} tpath_msg_type_t;

#define TPATH_IS_WATCH_TO_PHONE(t) (((uint8_t)(t)) >= 0x80u)

// ---------------------------------------------------------------------------
// HELLO (0x01) phone -> watch, CTRL
// ---------------------------------------------------------------------------

#define TPATH_PHONE_CAP_STATIC_MAPS   0x01u
#define TPATH_PHONE_CAP_ROUTES_API    0x02u
#define TPATH_PHONE_CAP_OSRM_FALLBACK  0x04u
#define TPATH_PHONE_CAP_MAPS_SDK      0x08u

#define TPATH_WATCH_CAP_PSRAM_8MB     0x01u
#define TPATH_WATCH_CAP_JPEG_DECODE   0x02u
#define TPATH_WATCH_CAP_RGB565        0x04u
#define TPATH_WATCH_CAP_ROUTE_GEOM    0x08u  /* keeps the decoded polyline in RAM */
#define TPATH_WATCH_CAP_STEP_ICONS    0x10u

typedef struct {
    uint8_t  proto_version;   /* TPATH_PROTO_VERSION                    */
    uint8_t  phone_caps;      /* TPATH_PHONE_CAP_*                      */
    uint16_t phone_app_version;
    uint32_t watch_caps;      /* TPATH_WATCH_CAP_*                      */
    uint16_t max_frame_bytes; /* sender's max whole-frame size         */
    uint8_t  name_len;
    /* uint8_t name[name_len]; UTF-8 device label, optional */
} __attribute__((packed)) tpath_hello_t;

#define TPATH_HELLO_FIXED_SIZE 11u

// ---------------------------------------------------------------------------
// HELLO_ACK (0x80) watch -> phone, EVENT
// ---------------------------------------------------------------------------

#define TPATH_REJECT_OK              0u
#define TPATH_REJECT_BAD_VERSION     1u
#define TPATH_REJECT_NO_PSRAM        2u
#define TPATH_REJECT_NO_JPEG         3u
#define TPATH_REJECT_BUSY            4u

typedef struct {
    uint8_t  proto_version;   /* echo                                            */
    uint8_t  accepted;        /* 1 = accepted, 0 = rejected                      */
    uint8_t  reason;          /* TPATH_REJECT_*                                  */
    uint32_t watch_caps;      /* TPATH_WATCH_CAP_*                               */
    uint16_t att_mtu;         /* negotiated ATT MTU (517 typical)                */
    uint16_t credit_window;   /* max unacked DATA frames in flight (default 8)  */
    uint16_t watch_app_version;
    uint16_t free_psram_kb;
} __attribute__((packed)) tpath_hello_ack_t;

#define TPATH_HELLO_ACK_SIZE 15u

// ---------------------------------------------------------------------------
// SET_VIEW (0x02) phone -> watch, CTRL
// ---------------------------------------------------------------------------

#define TPATH_VIEW_NORTH_UP   0u
#define TPATH_VIEW_HEADING_UP 1u
#define TPATH_VIEW_FOLLOW     2u

typedef struct {
    uint8_t  mode;        /* TPATH_VIEW_*                                     */
    uint8_t  zoom;        /* 0..22, informational                             */
    uint8_t  padding_pct; /* 0..40, margin around the route, in percent      */
    uint8_t  reserved;
} __attribute__((packed)) tpath_set_view_t;

#define TPATH_SET_VIEW_SIZE 4u

// ---------------------------------------------------------------------------
// SET_OPTIONS (0x05) phone -> watch, CTRL
// ---------------------------------------------------------------------------

#define TPATH_OPT_METRIC       0x01u
#define TPATH_OPT_VOICE        0x02u
#define TPATH_OPT_AUTO_REFRESH 0x04u
#define TPATH_OPT_HAPTIC       0x08u
#define TPATH_OPT_OFFROUTE_ALERT 0x10u

typedef struct {
    uint16_t flags;       /* TPATH_OPT_*                                       */
    uint16_t offroute_m;  /* metres off-route that triggers an alert          */
    uint16_t refresh_s;   /* basemap refresh period, seconds                  */
    uint16_t reserved;
} __attribute__((packed)) tpath_set_options_t;

#define TPATH_SET_OPTIONS_SIZE 8u

// ---------------------------------------------------------------------------
// ROUTE_META (0x10) phone -> watch, DATA
// ---------------------------------------------------------------------------

#define TPATH_ROUTE_FLAG_HAS_STEPS     0x01u
#define TPATH_ROUTE_FLAG_TRAFFIC_AWARE 0x02u
/* The basemap does NOT contain the route: the watch must draw the route
 * itself from the polyline. Set by the phone when the basemap came from a
 * provider that cannot bake a path into the image, or when no basemap is
 * sent at all. */
#define TPATH_ROUTE_FLAG_GEOMETRY_ONLY 0x04u
/* No basemap will follow this route: the watch navigates from the route
 * geometry alone and must not wait for a basemap. */
#define TPATH_ROUTE_FLAG_NO_BASEMAP    0x08u

typedef struct {
    uint32_t route_id;
    uint16_t polyline_len;   /* bytes of ASCII encoded polyline to follow   */
    uint16_t point_count;    /* decoded point count, informational           */
    uint32_t total_distance_m;
    uint32_t total_duration_s;
    uint16_t step_count;
    int32_t  south_e7;
    int32_t  west_e7;
    int32_t  north_e7;
    int32_t  east_e7;
    uint8_t  zoom_hint;
    uint8_t  flags;          /* TPATH_ROUTE_FLAG_*                            */
} __attribute__((packed)) tpath_route_meta_t;

#define TPATH_ROUTE_META_SIZE 36u

// ---------------------------------------------------------------------------
// POLYLINE_CHUNK (0x11) phone -> watch, DATA
// ---------------------------------------------------------------------------

typedef struct {
    uint16_t chunk_index;
    uint16_t chunk_count;
    /* uint8_t bytes[]; part of the ASCII encoded polyline */
} __attribute__((packed)) tpath_chunk_hdr_t;

#define TPATH_CHUNK_HDR_SIZE 4u

// ---------------------------------------------------------------------------
// STEP (0x12) phone -> watch, DATA
//
// The watch never parses Google's maneuver enums: the phone maps them onto
// the TPATH maneuver table below before transmitting.
// ---------------------------------------------------------------------------

typedef enum {
    TPATH_MAN_UNKNOWN           = 0x00,
    TPATH_MAN_DEPART            = 0x01,
    TPATH_MAN_ARRIVE            = 0x02,
    TPATH_MAN_STRAIGHT          = 0x03,
    TPATH_MAN_TURN_LEFT         = 0x04,
    TPATH_MAN_TURN_RIGHT        = 0x05,
    TPATH_MAN_SLIGHT_LEFT       = 0x06,
    TPATH_MAN_SLIGHT_RIGHT      = 0x07,
    TPATH_MAN_SHARP_LEFT        = 0x08,
    TPATH_MAN_SHARP_RIGHT       = 0x09,
    TPATH_MAN_UTURN             = 0x0A,
    TPATH_MAN_ROUNDABOUT_ENTER  = 0x0B,
    TPATH_MAN_ROUNDABOUT_EXIT   = 0x0C,
    TPATH_MAN_MERGE             = 0x0D,
    TPATH_MAN_FORK_LEFT         = 0x0E,
    TPATH_MAN_FORK_RIGHT        = 0x0F,
    TPATH_MAN_ON_RAMP           = 0x10,
    TPATH_MAN_OFF_RAMP          = 0x11,
    TPATH_MAN_FERRY             = 0x12,
    TPATH_MAN_KEEP_LEFT         = 0x13,
    TPATH_MAN_KEEP_RIGHT        = 0x14,
    TPATH_MAN_CONTINUE          = 0x15,
} tpath_maneuver_t;

typedef struct {
    uint16_t step_index;
    uint8_t  maneuver;        /* tpath_maneuver_t                              */
    uint8_t  flags;           /* bit0 HAS_TEXT                                 */
    int32_t  lat_e7;          /* location of the maneuver, degrees x 1e7      */
    int32_t  lon_e7;
    uint8_t  text_len;
    /* uint8_t text[text_len]; UTF-8 instruction, <= TPATH_MAX_TEXT */
} __attribute__((packed)) tpath_step_t;

#define TPATH_STEP_FIXED_SIZE 13u

#define TPATH_STEP_HAS_TEXT 0x01u

// ---------------------------------------------------------------------------
// HAZARD (0x17) phone -> watch, DATA
//
// One hazard ahead of the driver: a speed camera today, other kinds later.
// Sent only when it changes, without ACK_REQUIRED. kind == TPATH_HAZARD_NONE
// clears the alert, so the watch never has to time it out.
// ---------------------------------------------------------------------------

#define TPATH_HAZARD_NONE         0x00u
#define TPATH_HAZARD_SPEED_CAMERA 0x01u

typedef struct {
    uint8_t  kind;            /* TPATH_HAZARD_*                              */
    uint8_t  speed_limit_kmh; /* 0 when the source has no limit              */
    uint16_t distance_m;      /* along the route, 0 when unknown             */
    int32_t  lat_e7;
    int32_t  lon_e7;
} __attribute__((packed)) tpath_hazard_t;

#define TPATH_HAZARD_SIZE 12u

// ---------------------------------------------------------------------------
// FIX (0x13) phone -> watch, DATA
// ---------------------------------------------------------------------------

#define TPATH_FIX_VALID      0x01u
#define TPATH_FIX_HAS_BEARING 0x02u
#define TPATH_FIX_IS_MOVING  0x04u

typedef struct {
    int32_t  lat_e7;
    int32_t  lon_e7;
    uint16_t speed_cms;      /* cm/s                                            */
    uint16_t bearing_deg_x10;/* degrees x 10, 0..3599                          */
    uint16_t accuracy_cm;    /* horizontal accuracy                             */
    uint32_t unix_time;      /* seconds since epoch, UTC                        */
    uint8_t  satellites;
    uint8_t  flags;          /* TPATH_FIX_*                                     */
} __attribute__((packed)) tpath_fix_t;

#define TPATH_FIX_SIZE 20u

// ---------------------------------------------------------------------------
// BASEMAP_BEGIN (0x14) / CHUNK (0x15) / END (0x16) phone -> watch, DATA
// ---------------------------------------------------------------------------

#define TPATH_BASEMAP_FORMAT_JPEG 1u

typedef struct {
    uint32_t map_id;
    uint32_t jpeg_len;   /* total JPEG byte count                          */
    uint16_t width;      /* pixel width of the decoded image                */
    uint16_t height;
    uint16_t crc16;      /* CRC-16/CCITT-FALSE over the whole JPEG         */
    uint8_t  zoom;
    uint8_t  format;     /* TPATH_BASEMAP_FORMAT_JPEG                      */
    int32_t  south_e7;   /* geographic bounds covered by the image          */
    int32_t  west_e7;
    int32_t  north_e7;
    int32_t  east_e7;
} __attribute__((packed)) tpath_basemap_begin_t;

#define TPATH_BASEMAP_BEGIN_SIZE 32u

typedef struct {
    uint32_t map_id;
    uint16_t crc16;      /* repeat of the value announced in BEGIN         */
} __attribute__((packed)) tpath_basemap_end_t;

#define TPATH_BASEMAP_END_SIZE 6u

// ---------------------------------------------------------------------------
// ACK (0x83) watch -> phone
//
// Only the watch acknowledges: every phone -> watch frame has a dedicated
// reply (HELLO_ACK, ROUTE_READY, BASEMAP_READY, PONG), so a generic
// phone -> watch ACK would be redundant.
// ---------------------------------------------------------------------------

typedef struct {
    uint16_t ack_seq;    /* highest sequence received with no gap before it */
    uint32_t bitmap;     /* bit i set => seq (ack_seq + 1 + i) received     */
    uint8_t  nack_count;
    /* uint16_t nack_seq[nack_count]; sequences still missing              */
} __attribute__((packed)) tpath_ack_t;

#define TPATH_ACK_FIXED_SIZE 7u

// ---------------------------------------------------------------------------
// CREDIT (0x84) watch -> phone
// ---------------------------------------------------------------------------

typedef struct {
    uint16_t window;     /* max unacked DATA frames the watch will accept   */
} __attribute__((packed)) tpath_credit_t;

#define TPATH_CREDIT_SIZE 2u

// ---------------------------------------------------------------------------
// REQUEST (0x85) watch -> phone
// ---------------------------------------------------------------------------

typedef enum {
    TPATH_REQ_ROUTE_REFRESH   = 0x01,
    TPATH_REQ_BASEMAP_REFRESH = 0x02,
    TPATH_REQ_REROUTE         = 0x03,
    TPATH_REQ_RECENTER        = 0x04,
    TPATH_REQ_ROUTE_EXPIRED   = 0x05,
} tpath_request_code_t;

typedef struct {
    uint8_t  code;       /* tpath_request_code_t                             */
    uint16_t value;      /* context, e.g. requested zoom for RECENTER       */
} __attribute__((packed)) tpath_request_t;

#define TPATH_REQUEST_SIZE 3u

// ---------------------------------------------------------------------------
// UI_EVENT (0x86) watch -> phone
// ---------------------------------------------------------------------------

typedef enum {
    TPATH_UI_TAP        = 0x01,
    TPATH_UI_LONG_PRESS = 0x02,
    TPATH_UI_BUTTON_A   = 0x03,
    TPATH_UI_BUTTON_B   = 0x04,
    TPATH_UI_SHAKE      = 0x05,
} tpath_ui_event_t;

typedef struct {
    uint8_t  event;      /* tpath_ui_event_t                                 */
    int16_t  x;          /* touch coordinate, -1 if not a touch             */
    int16_t  y;
} __attribute__((packed)) tpath_ui_event_payload_t;

#define TPATH_UI_EVENT_SIZE 5u

// ---------------------------------------------------------------------------
// STATE (0x87) watch -> phone
// ---------------------------------------------------------------------------

typedef enum {
    TPATH_STATE_BOOT           = 0x00,
    TPATH_STATE_IDLE           = 0x01,  /* advertising, no phone connected   */
    TPATH_STATE_CONNECTING     = 0x02,
    TPATH_STATE_HANDSHAKE      = 0x03,
    TPATH_STATE_ROUTE_READY    = 0x04,  /* geometry decoded, no basemap yet  */
    TPATH_STATE_BASEMAP_LOADING = 0x05,
    TPATH_STATE_NAVIGATING     = 0x06,
    TPATH_STATE_DEGRADED       = 0x07,  /* no fix / stale basemap / off-route */
    TPATH_STATE_SLEEPING       = 0x08,
    TPATH_STATE_ERROR          = 0x09,
} tpath_state_t;

typedef struct {
    uint8_t  state;       /* tpath_state_t                                   */
    uint8_t  reason;
    uint8_t  battery_pct;
    int8_t   rssi_dbm;
    uint16_t free_psram_kb;
    uint16_t free_dram_kb;
    uint32_t uptime_s;
} __attribute__((packed)) tpath_state_payload_t;

#define TPATH_STATE_SIZE 12u

// ---------------------------------------------------------------------------
// ERROR (0x88) watch -> phone
// ---------------------------------------------------------------------------

typedef enum {
    TPATH_ERR_BAD_MAGIC       = 0x0001,
    TPATH_ERR_BAD_VERSION     = 0x0002,
    TPATH_ERR_BAD_LENGTH      = 0x0003,
    TPATH_ERR_UNKNOWN_TYPE    = 0x0004,
    TPATH_ERR_CRC             = 0x0005,
    TPATH_ERR_NO_MEMORY       = 0x0006,
    TPATH_ERR_JPEG_DECODE     = 0x0007,
    TPATH_ERR_POLYLINE        = 0x0008,
    TPATH_ERR_SEQUENCE        = 0x0009,
    TPATH_ERR_TIMEOUT         = 0x000A,
    TPATH_ERR_STATE           = 0x000B,
    TPATH_ERR_UNSUPPORTED     = 0x000C,
} tpath_error_code_t;

typedef struct {
    uint16_t code;       /* tpath_error_code_t                              */
    uint8_t  detail;
    uint8_t  text_len;
    /* uint8_t text[text_len]; UTF-8, optional */
} __attribute__((packed)) tpath_error_t;

#define TPATH_ERROR_FIXED_SIZE 4u

// ---------------------------------------------------------------------------
// ROUTE_READY (0x81) / BASEMAP_READY (0x82) watch -> phone
// ---------------------------------------------------------------------------

typedef struct {
    uint32_t route_id;
    uint16_t decoded_points;
    uint16_t decode_ms;
} __attribute__((packed)) tpath_route_ready_t;

#define TPATH_ROUTE_READY_SIZE 8u

typedef struct {
    uint32_t map_id;
    uint16_t decode_ms;
    uint8_t  crc_ok;
    uint8_t  reserved;
} __attribute__((packed)) tpath_basemap_ready_t;

#define TPATH_BASEMAP_READY_SIZE 8u

// ---------------------------------------------------------------------------
// PING (0x04) / PONG (0x89)
// ---------------------------------------------------------------------------

typedef struct {
    uint32_t token;
} __attribute__((packed)) tpath_ping_t;

#define TPATH_PING_SIZE 4u

// ---------------------------------------------------------------------------
// STATUS characteristic payload (read from TPATH_CHAR_STATUS_UUID)
// ---------------------------------------------------------------------------

typedef struct {
    uint8_t  state;          /* tpath_state_t                                */
    uint8_t  has_route;
    uint8_t  has_basemap;
    uint8_t  reserved;
    uint32_t route_id;
    uint32_t map_id;
    uint16_t route_age_s;
    uint16_t free_psram_kb;
} __attribute__((packed)) tpath_status_t;

#define TPATH_STATUS_SIZE 16u

// ---------------------------------------------------------------------------
// Compile-time layout validation
//
// Every size constant above is asserted against the real struct size, so a
// padding or field-order mistake fails the build instead of corrupting the
// wire format. Keep this block in sync with the struct definitions.
// ---------------------------------------------------------------------------

TPATH_STATIC_ASSERT(sizeof(tpath_hello_t)            == TPATH_HELLO_FIXED_SIZE,   "hello");
TPATH_STATIC_ASSERT(sizeof(tpath_hello_ack_t)        == TPATH_HELLO_ACK_SIZE,     "hello_ack");
TPATH_STATIC_ASSERT(sizeof(tpath_set_view_t)         == TPATH_SET_VIEW_SIZE,      "set_view");
TPATH_STATIC_ASSERT(sizeof(tpath_set_options_t)      == TPATH_SET_OPTIONS_SIZE,   "set_options");
TPATH_STATIC_ASSERT(sizeof(tpath_route_meta_t)       == TPATH_ROUTE_META_SIZE,    "route_meta");
TPATH_STATIC_ASSERT(sizeof(tpath_chunk_hdr_t)        == TPATH_CHUNK_HDR_SIZE,     "chunk_hdr");
TPATH_STATIC_ASSERT(sizeof(tpath_step_t)             == TPATH_STEP_FIXED_SIZE,    "step");
TPATH_STATIC_ASSERT(sizeof(tpath_hazard_t)          == TPATH_HAZARD_SIZE,       "hazard");
TPATH_STATIC_ASSERT(sizeof(tpath_fix_t)              == TPATH_FIX_SIZE,           "fix");
TPATH_STATIC_ASSERT(sizeof(tpath_basemap_begin_t)    == TPATH_BASEMAP_BEGIN_SIZE, "basemap_begin");
TPATH_STATIC_ASSERT(sizeof(tpath_basemap_end_t)      == TPATH_BASEMAP_END_SIZE,   "basemap_end");
TPATH_STATIC_ASSERT(sizeof(tpath_ack_t)              == TPATH_ACK_FIXED_SIZE,     "ack");
TPATH_STATIC_ASSERT(sizeof(tpath_credit_t)           == TPATH_CREDIT_SIZE,        "credit");
TPATH_STATIC_ASSERT(sizeof(tpath_request_t)          == TPATH_REQUEST_SIZE,       "request");
TPATH_STATIC_ASSERT(sizeof(tpath_ui_event_payload_t) == TPATH_UI_EVENT_SIZE,      "ui_event");
TPATH_STATIC_ASSERT(sizeof(tpath_state_payload_t)    == TPATH_STATE_SIZE,         "state");
TPATH_STATIC_ASSERT(sizeof(tpath_error_t)            == TPATH_ERROR_FIXED_SIZE,   "error");
TPATH_STATIC_ASSERT(sizeof(tpath_route_ready_t)       == TPATH_ROUTE_READY_SIZE,   "route_ready");
TPATH_STATIC_ASSERT(sizeof(tpath_basemap_ready_t)    == TPATH_BASEMAP_READY_SIZE, "basemap_ready");
TPATH_STATIC_ASSERT(sizeof(tpath_ping_t)             == TPATH_PING_SIZE,          "ping");
TPATH_STATIC_ASSERT(sizeof(tpath_status_t)           == TPATH_STATUS_SIZE,        "status");

// ---------------------------------------------------------------------------
// Reliability defaults
// ---------------------------------------------------------------------------

#define TPATH_DEFAULT_CREDIT_WINDOW 8u
#define TPATH_ACK_RTO_MS            500u
#define TPATH_ACK_MAX_RETRIES       3u
#define TPATH_RECONNECT_DELAY_MS    1500u

// ---------------------------------------------------------------------------
// CRC-16/CCITT-FALSE (poly 0x1021, init 0xFFFF, no reflection, no xorout)
// ---------------------------------------------------------------------------

static inline uint16_t tpath_crc16(const uint8_t * data, size_t len)
{
    uint16_t crc = 0xFFFFu;
    for (size_t i = 0; i < len; ++i) {
        crc ^= (uint16_t)((uint16_t)data[i] << 8);
        for (int bit = 0; bit < 8; ++bit) {
            crc = (crc & 0x8000u) ? (uint16_t)((crc << 1) ^ 0x1021u)
                                  : (uint16_t)(crc << 1);
        }
    }
    return crc;
}

// ---------------------------------------------------------------------------
// Small helpers
// ---------------------------------------------------------------------------

static inline void tpath_put_u16le(uint8_t * p, uint16_t v)
{
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
}

static inline void tpath_put_u32le(uint8_t * p, uint32_t v)
{
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
    p[2] = (uint8_t)((v >> 16) & 0xFFu);
    p[3] = (uint8_t)((v >> 24) & 0xFFu);
}

static inline uint16_t tpath_get_u16le(const uint8_t * p)
{
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static inline uint32_t tpath_get_u32le(const uint8_t * p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

/* Signed latitude/longitude in E7 fixed point. */
static inline int32_t tpath_deg_to_e7(double degrees)
{
    return (int32_t)(degrees * 1e7);
}

static inline double tpath_e7_to_deg(int32_t e7)
{
    return (double)e7 / 1e7;
}

#ifdef __cplusplus
}
#endif

#endif  // TRIP_PATH_PROTOCOL_H_
