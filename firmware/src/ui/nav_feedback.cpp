// nav_feedback.cpp — non-blocking directional audio chimes and haptics.
//
// SPDX-License-Identifier: MIT
#include "ui/nav_feedback.h"

#include <Arduino.h>
#include <M5Unified.h>

#include <algorithm>

#include "trip_path_protocol.h"

namespace watch {
namespace ui {
namespace {

constexpr int kUiChannel = 1;

bool is_left_maneuver(uint8_t m)
{
    return m == TPATH_MAN_TURN_LEFT || m == TPATH_MAN_SLIGHT_LEFT ||
           m == TPATH_MAN_SHARP_LEFT || m == TPATH_MAN_FORK_LEFT ||
           m == TPATH_MAN_KEEP_LEFT;
}

bool is_roundabout_or_uturn(uint8_t m)
{
    return m == TPATH_MAN_ROUNDABOUT_ENTER || m == TPATH_MAN_ROUNDABOUT_EXIT ||
           m == TPATH_MAN_UTURN;
}

}  // namespace

void NavFeedback::apply_config(const NavConfig & cfg)
{
    sound_enabled_ = cfg.sound_enabled;
    speaker_volume_ = cfg.speaker_volume;
    haptic_enabled_ = cfg.haptic_enabled;
    haptic_strength_ = cfg.haptic_strength;
    if (M5.Speaker.isEnabled()) {
        if (!M5.Speaker.isRunning()) {
            M5.Speaker.begin();
        }
        M5.Speaker.setVolume(speaker_volume_);
    }
    if (!sound_enabled_ && M5.Speaker.isEnabled()) {
        tone_head_ = tone_tail_ = 0;
        tone_busy_ = false;
        M5.Speaker.stop(kUiChannel);
    }
    if (!haptic_enabled_) {
        vib_head_ = vib_tail_ = 0;
        vib_on_ = vib_gap_ = false;
        M5.Power.setVibration(0);
    }
}

void NavFeedback::clear_queues()
{
    tone_head_ = tone_tail_ = 0;
    tone_busy_ = false;
    vib_head_ = vib_tail_ = 0;
    vib_on_ = vib_gap_ = false;
}

void NavFeedback::stop()
{
    clear_queues();
    M5.Power.setVibration(0);
    if (M5.Speaker.isEnabled()) {
        M5.Speaker.stop(kUiChannel);
    }
}

void NavFeedback::push_tone(uint16_t freq_hz, uint16_t dur_ms, uint16_t gap_ms)
{
    if (!sound_enabled_ || !M5.Speaker.isEnabled() || dur_ms == 0) {
        return;
    }
    const size_t next = (tone_tail_ + 1) % kQueueCap;
    if (next == tone_head_) {
        return;
    }
    tone_q_[tone_tail_] = {freq_hz, dur_ms, gap_ms};
    tone_tail_ = next;
}

void NavFeedback::push_vib(uint16_t dur_ms, uint16_t gap_ms, uint8_t strength)
{
    if (!haptic_enabled_ || dur_ms == 0) {
        return;
    }
    const size_t next = (vib_tail_ + 1) % kQueueCap;
    if (next == vib_head_) {
        return;
    }
    const uint8_t s = static_cast<uint8_t>(std::max<int>(80, strength));
    vib_q_[vib_tail_] = {dur_ms, gap_ms, s};
    vib_tail_ = next;
}

void NavFeedback::tick(uint32_t now_ms)
{
    // Advance speaker queue on virtual channel 1.
    if (tone_busy_) {
        if (static_cast<int32_t>(now_ms - tone_next_ms_) >= 0) {
            tone_busy_ = false;
        }
    }
    if (!tone_busy_ && tone_head_ != tone_tail_) {
        const ToneStep st = tone_q_[tone_head_];
        tone_head_ = (tone_head_ + 1) % kQueueCap;
        if (sound_enabled_ && M5.Speaker.isEnabled()) {
            M5.Speaker.setVolume(speaker_volume_);
            M5.Speaker.tone(static_cast<float>(st.freq_hz), st.dur_ms,
                            kUiChannel, true);
        }
        tone_busy_ = true;
        tone_next_ms_ = now_ms + st.dur_ms + st.gap_ms;
    }

    // Advance haptic queue.
    if (vib_on_) {
        if (static_cast<int32_t>(now_ms - vib_next_ms_) >= 0) {
            M5.Power.setVibration(0);
            vib_on_ = false;
            if (vib_pending_gap_ms_ > 0) {
                vib_gap_ = true;
                vib_next_ms_ = now_ms + vib_pending_gap_ms_;
                vib_pending_gap_ms_ = 0;
            }
        }
    } else if (vib_gap_) {
        if (static_cast<int32_t>(now_ms - vib_next_ms_) >= 0) {
            vib_gap_ = false;
        }
    }
    if (!vib_on_ && !vib_gap_ && vib_head_ != vib_tail_) {
        const VibStep v = vib_q_[vib_head_];
        vib_head_ = (vib_head_ + 1) % kQueueCap;
        if (haptic_enabled_) {
            M5.Power.setVibration(v.strength);
            vib_on_ = true;
            vib_next_ms_ = now_ms + v.dur_ms;
            vib_pending_gap_ms_ = v.gap_ms;
        }
    }
}

void NavFeedback::play_ble_linked()
{
    push_tone(1319, 45, 25);
    push_vib(30, 0, static_cast<uint8_t>(std::max<int>(80, haptic_strength_ - 30)));
}

void NavFeedback::play_mode_click()
{
    push_tone(1760, 22, 10);
    push_vib(18, 0, static_cast<uint8_t>(std::max<int>(80, haptic_strength_ - 45)));
}

void NavFeedback::play_turn_pre(uint8_t maneuver)
{
    if (is_roundabout_or_uturn(maneuver)) {
        push_tone(988, 65, 45);
        push_tone(1319, 65, 45);
        push_tone(1568, 80, 20);
        push_vib(140, 80, haptic_strength_);
        push_vib(55, 0, haptic_strength_);
    } else if (is_left_maneuver(maneuver)) {
        // Left: 2 quick pulses + 880 -> 1175 Hz
        push_tone(880, 60, 50);
        push_tone(1175, 70, 20);
        push_vib(55, 70, haptic_strength_);
        push_vib(55, 0, haptic_strength_);
    } else {
        // Right / default: 1 pulse + 1047 -> 1319 Hz
        push_tone(1047, 60, 45);
        push_tone(1319, 75, 20);
        push_vib(85, 0, haptic_strength_);
    }
}

void NavFeedback::play_turn_imminent(uint8_t maneuver)
{
    const uint8_t strong = static_cast<uint8_t>(std::min<int>(255, haptic_strength_ + 35));
    if (is_roundabout_or_uturn(maneuver)) {
        push_tone(1047, 70, 40);
        push_tone(1319, 70, 40);
        push_tone(1760, 110, 20);
        push_vib(180, 70, strong);
        push_vib(70, 0, strong);
    } else if (is_left_maneuver(maneuver)) {
        push_tone(880, 55, 35);
        push_tone(1175, 55, 35);
        push_tone(1568, 95, 20);
        push_vib(70, 65, strong);
        push_vib(70, 0, strong);
    } else {
        push_tone(1047, 55, 35);
        push_tone(1319, 55, 35);
        push_tone(1760, 95, 20);
        push_vib(120, 0, strong);
    }
}

void NavFeedback::play_speed_camera()
{
    const uint8_t strong = static_cast<uint8_t>(std::min<int>(255, haptic_strength_ + 40));
    push_tone(2400, 65, 50);
    push_tone(2800, 85, 25);
    push_vib(45, 55, strong);
    push_vib(45, 55, strong);
    push_vib(60, 0, strong);
}

void NavFeedback::play_off_route()
{
    const uint8_t strong = static_cast<uint8_t>(std::min<int>(255, haptic_strength_ + 25));
    push_tone(740, 80, 55);
    push_tone(520, 130, 25);
    push_vib(60, 60, strong);
    push_vib(60, 60, strong);
    push_vib(60, 0, strong);
}

void NavFeedback::play_arrival()
{
    push_tone(1047, 80, 35);
    push_tone(1319, 80, 35);
    push_tone(1568, 80, 35);
    push_tone(2093, 180, 25);
    push_vib(90, 90, haptic_strength_);
    push_vib(140, 0, haptic_strength_);
}

}  // namespace ui
}  // namespace watch
