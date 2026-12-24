// nav_config.h — versioned NVS configuration for Wayfinder v2.
//
// SPDX-License-Identifier: MIT
#pragma once

#include <cstddef>
#include <cstdint>

namespace watch {

struct NavConfig {
    uint8_t default_mode = 0;    // 0=Map, 1=GreenGlance, 2=Compass, 3=Telemetry
    uint8_t theme = 0;           // 0=Day, 1=Night, 2=Auto
    uint8_t default_zoom = 15;   // 13..18
    bool metric_units = true;
    uint8_t usb_brightness = 230; // 80..255
    uint8_t bat_brightness = 155; // 50..230
    bool sound_enabled = true;    // ON by default per rider UX spec
    uint8_t speaker_volume = 128; // 0..255
    bool haptic_enabled = true;
    uint8_t haptic_strength = 200; // 80..255
    uint16_t pre_turn_m = 150;     // 50..500
    uint16_t imminent_m = 40;      // 15..120
    bool camera_alert = true;
    bool offroute_alert = true;
    char tz[64] = "CET-1CEST,M3.5.0,M10.5.0/3";
    char city[24] = "ZURICH";
};

void reset_nav_config(NavConfig & cfg);
void clamp_nav_config(NavConfig & cfg);
bool load_nav_config(NavConfig & cfg);
bool save_nav_config(const NavConfig & cfg);

/// Serialize NavConfig into a JSON object string (no external JSON library).
bool format_nav_config_json(const NavConfig & cfg, char * out, size_t out_len);

/// Apply partial or full JSON updates onto `cfg`. Rejects malformed objects.
bool parse_nav_config_json(const char * json, size_t len, NavConfig & cfg);

}  // namespace watch
