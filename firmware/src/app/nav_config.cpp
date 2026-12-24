// nav_config.cpp — versioned NVS persistence and lightweight JSON codec.
//
// SPDX-License-Identifier: MIT
#include "app/nav_config.h"

#include <Preferences.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace watch {
namespace {

constexpr const char * kNs = "wayfinder";
constexpr uint8_t kSchemaVersion = 1;

void copy_safe_str(char * dst, size_t dst_len, const char * src)
{
    if (dst == nullptr || dst_len == 0) {
        return;
    }
    if (src == nullptr) {
        dst[0] = '\0';
        return;
    }
    size_t i = 0;
    while (i + 1 < dst_len && src[i] != '\0') {
        const unsigned char c = static_cast<unsigned char>(src[i]);
        dst[i] = (c >= 32 && c < 127 && c != '"' && c != '\\')
                     ? static_cast<char>(c)
                     : ' ';
        ++i;
    }
    dst[i] = '\0';
}

const char * find_key_value(const char * json, size_t len, const char * key)
{
    if (json == nullptr || key == nullptr) {
        return nullptr;
    }
    char needle[40];
    const int nlen = std::snprintf(needle, sizeof(needle), "\"%s\"", key);
    if (nlen <= 0 || static_cast<size_t>(nlen) >= sizeof(needle)) {
        return nullptr;
    }
    const char * end = json + len;
    const char * p = json;
    while (p < end) {
        const char * hit = std::strstr(p, needle);
        if (hit == nullptr || hit >= end) {
            return nullptr;
        }
        const char * after = hit + nlen;
        while (after < end && std::isspace(static_cast<unsigned char>(*after))) {
            ++after;
        }
        if (after < end && *after == ':') {
            ++after;
            while (after < end && std::isspace(static_cast<unsigned char>(*after))) {
                ++after;
            }
            return after < end ? after : nullptr;
        }
        p = hit + nlen;
    }
    return nullptr;
}

bool read_int(const char * json, size_t len, const char * key, long * out)
{
    const char * v = find_key_value(json, len, key);
    if (v == nullptr) {
        return false;
    }
    char * endptr = nullptr;
    const long val = std::strtol(v, &endptr, 10);
    if (endptr == v) {
        return false;
    }
    *out = val;
    return true;
}

bool read_bool(const char * json, size_t len, const char * key, bool * out)
{
    const char * v = find_key_value(json, len, key);
    if (v == nullptr) {
        return false;
    }
    if (std::strncmp(v, "true", 4) == 0) {
        *out = true;
        return true;
    }
    if (std::strncmp(v, "false", 5) == 0) {
        *out = false;
        return true;
    }
    if (*v == '1') {
        *out = true;
        return true;
    }
    if (*v == '0') {
        *out = false;
        return true;
    }
    return false;
}

bool read_str(const char * json, size_t len, const char * key, char * out,
              size_t out_len)
{
    const char * v = find_key_value(json, len, key);
    if (v == nullptr || *v != '"') {
        return false;
    }
    ++v;
    const char * end = json + len;
    size_t i = 0;
    while (v < end && *v != '"') {
        if (*v == '\\' && v + 1 < end) {
            ++v;
        }
        if (i + 1 < out_len) {
            const unsigned char c = static_cast<unsigned char>(*v);
            if (c >= 32 && c < 127) {
                out[i++] = static_cast<char>(c);
            }
        }
        ++v;
    }
    if (v >= end || *v != '"') {
        return false;
    }
    out[i] = '\0';
    return true;
}

}  // namespace

void reset_nav_config(NavConfig & cfg)
{
    cfg = NavConfig{};
}

void clamp_nav_config(NavConfig & cfg)
{
    if (cfg.default_mode > 3) cfg.default_mode = 0;
    if (cfg.theme > 2) cfg.theme = 0;
    cfg.default_zoom = static_cast<uint8_t>(std::max<int>(13, std::min<int>(18, cfg.default_zoom)));
    cfg.usb_brightness = static_cast<uint8_t>(std::max<int>(80, std::min<int>(255, cfg.usb_brightness)));
    cfg.bat_brightness = static_cast<uint8_t>(std::max<int>(50, std::min<int>(230, cfg.bat_brightness)));
    cfg.haptic_strength = static_cast<uint8_t>(std::max<int>(80, std::min<int>(255, cfg.haptic_strength)));
    cfg.pre_turn_m = static_cast<uint16_t>(std::max<int>(50, std::min<int>(500, cfg.pre_turn_m)));
    cfg.imminent_m = static_cast<uint16_t>(std::max<int>(15, std::min<int>(120, cfg.imminent_m)));
    if (cfg.imminent_m >= cfg.pre_turn_m) {
        cfg.imminent_m = static_cast<uint16_t>(std::max<int>(15, cfg.pre_turn_m - 20));
    }
    copy_safe_str(cfg.tz, sizeof(cfg.tz), cfg.tz[0] ? cfg.tz : "UTC0");
    copy_safe_str(cfg.city, sizeof(cfg.city), cfg.city[0] ? cfg.city : "ZURICH");
}

bool load_nav_config(NavConfig & cfg)
{
    reset_nav_config(cfg);
    Preferences prefs;
    if (!prefs.begin(kNs, true)) {
        return false;
    }
    const uint8_t ver = prefs.getUChar("ver", 0);
    if (ver != kSchemaVersion) {
        prefs.end();
        return false;
    }
    cfg.default_mode = prefs.getUChar("dmode", cfg.default_mode);
    cfg.theme = prefs.getUChar("theme", cfg.theme);
    cfg.default_zoom = prefs.getUChar("dzoom", cfg.default_zoom);
    cfg.metric_units = prefs.getBool("metric", cfg.metric_units);
    cfg.usb_brightness = prefs.getUChar("ubri", cfg.usb_brightness);
    cfg.bat_brightness = prefs.getUChar("bbri", cfg.bat_brightness);
    cfg.sound_enabled = prefs.getBool("snd", cfg.sound_enabled);
    cfg.speaker_volume = prefs.getUChar("vol", cfg.speaker_volume);
    cfg.haptic_enabled = prefs.getBool("hap", cfg.haptic_enabled);
    cfg.haptic_strength = prefs.getUChar("hstr", cfg.haptic_strength);
    cfg.pre_turn_m = prefs.getUShort("prem", cfg.pre_turn_m);
    cfg.imminent_m = prefs.getUShort("immm", cfg.imminent_m);
    cfg.camera_alert = prefs.getBool("cam", cfg.camera_alert);
    cfg.offroute_alert = prefs.getBool("offr", cfg.offroute_alert);
    char tmp_tz[sizeof(cfg.tz)] = {};
    if (prefs.getString("tz", tmp_tz, sizeof(tmp_tz)) > 0 && tmp_tz[0] != '\0') {
        copy_safe_str(cfg.tz, sizeof(cfg.tz), tmp_tz);
    }
    char tmp_city[sizeof(cfg.city)] = {};
    if (prefs.getString("city", tmp_city, sizeof(tmp_city)) > 0 && tmp_city[0] != '\0') {
        copy_safe_str(cfg.city, sizeof(cfg.city), tmp_city);
    }
    prefs.end();
    clamp_nav_config(cfg);
    return true;
}

bool save_nav_config(const NavConfig & raw)
{
    NavConfig cfg = raw;
    clamp_nav_config(cfg);
    Preferences prefs;
    if (!prefs.begin(kNs, false)) {
        return false;
    }
    prefs.putUChar("ver", kSchemaVersion);
    prefs.putUChar("dmode", cfg.default_mode);
    prefs.putUChar("theme", cfg.theme);
    prefs.putUChar("dzoom", cfg.default_zoom);
    prefs.putBool("metric", cfg.metric_units);
    prefs.putUChar("ubri", cfg.usb_brightness);
    prefs.putUChar("bbri", cfg.bat_brightness);
    prefs.putBool("snd", cfg.sound_enabled);
    prefs.putUChar("vol", cfg.speaker_volume);
    prefs.putBool("hap", cfg.haptic_enabled);
    prefs.putUChar("hstr", cfg.haptic_strength);
    prefs.putUShort("prem", cfg.pre_turn_m);
    prefs.putUShort("immm", cfg.imminent_m);
    prefs.putBool("cam", cfg.camera_alert);
    prefs.putBool("offr", cfg.offroute_alert);
    prefs.putString("tz", cfg.tz);
    prefs.putString("city", cfg.city);
    prefs.end();
    return true;
}

bool format_nav_config_json(const NavConfig & raw, char * out, size_t out_len)
{
    if (out == nullptr || out_len < 64) {
        return false;
    }
    NavConfig cfg = raw;
    clamp_nav_config(cfg);
    const int n = std::snprintf(
        out, out_len,
        "{\"default_mode\":%u,\"theme\":%u,\"default_zoom\":%u,"
        "\"metric_units\":%s,\"usb_brightness\":%u,\"bat_brightness\":%u,"
        "\"sound_enabled\":%s,\"speaker_volume\":%u,\"haptic_enabled\":%s,"
        "\"haptic_strength\":%u,\"pre_turn_m\":%u,\"imminent_m\":%u,"
        "\"camera_alert\":%s,\"offroute_alert\":%s,"
        "\"tz\":\"%s\",\"city\":\"%s\"}",
        static_cast<unsigned>(cfg.default_mode),
        static_cast<unsigned>(cfg.theme),
        static_cast<unsigned>(cfg.default_zoom),
        cfg.metric_units ? "true" : "false",
        static_cast<unsigned>(cfg.usb_brightness),
        static_cast<unsigned>(cfg.bat_brightness),
        cfg.sound_enabled ? "true" : "false",
        static_cast<unsigned>(cfg.speaker_volume),
        cfg.haptic_enabled ? "true" : "false",
        static_cast<unsigned>(cfg.haptic_strength),
        static_cast<unsigned>(cfg.pre_turn_m),
        static_cast<unsigned>(cfg.imminent_m),
        cfg.camera_alert ? "true" : "false",
        cfg.offroute_alert ? "true" : "false",
        cfg.tz, cfg.city);
    return n > 0 && static_cast<size_t>(n) < out_len;
}

bool parse_nav_config_json(const char * json, size_t len, NavConfig & cfg)
{
    if (json == nullptr || len < 2) {
        return false;
    }
    // Enforce outer JSON object braces (single-object rule).
    size_t start = 0;
    while (start < len && std::isspace(static_cast<unsigned char>(json[start]))) {
        ++start;
    }
    size_t end = len;
    while (end > start && std::isspace(static_cast<unsigned char>(json[end - 1]))) {
        --end;
    }
    if (end - start < 2 || json[start] != '{' || json[end - 1] != '}') {
        return false;
    }

    NavConfig next = cfg;
    long iv = 0;
    bool bv = false;
    if (read_int(json, len, "default_mode", &iv)) next.default_mode = static_cast<uint8_t>(iv);
    if (read_int(json, len, "theme", &iv)) next.theme = static_cast<uint8_t>(iv);
    if (read_int(json, len, "default_zoom", &iv)) next.default_zoom = static_cast<uint8_t>(iv);
    if (read_bool(json, len, "metric_units", &bv)) next.metric_units = bv;
    if (read_int(json, len, "usb_brightness", &iv)) next.usb_brightness = static_cast<uint8_t>(iv);
    if (read_int(json, len, "bat_brightness", &iv)) next.bat_brightness = static_cast<uint8_t>(iv);
    if (read_bool(json, len, "sound_enabled", &bv)) next.sound_enabled = bv;
    if (read_int(json, len, "speaker_volume", &iv)) next.speaker_volume = static_cast<uint8_t>(iv);
    if (read_bool(json, len, "haptic_enabled", &bv)) next.haptic_enabled = bv;
    if (read_int(json, len, "haptic_strength", &iv)) next.haptic_strength = static_cast<uint8_t>(iv);
    if (read_int(json, len, "pre_turn_m", &iv)) next.pre_turn_m = static_cast<uint16_t>(iv);
    if (read_int(json, len, "imminent_m", &iv)) next.imminent_m = static_cast<uint16_t>(iv);
    if (read_bool(json, len, "camera_alert", &bv)) next.camera_alert = bv;
    if (read_bool(json, len, "offroute_alert", &bv)) next.offroute_alert = bv;
    read_str(json, len, "tz", next.tz, sizeof(next.tz));
    read_str(json, len, "city", next.city, sizeof(next.city));
    clamp_nav_config(next);
    cfg = next;
    return true;
}

}  // namespace watch
