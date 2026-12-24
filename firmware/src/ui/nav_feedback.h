// nav_feedback.h — non-blocking directional audio chimes and haptics.
//
// Uses M5.Speaker virtual channel 1 (ES8311 + AW8737A) and M5.Power
// vibration (M5IOE1 PWM) with state-machine queues so loop() never blocks.
//
// SPDX-License-Identifier: MIT
#pragma once

#include <cstdint>

#include "app/nav_config.h"

namespace watch {
namespace ui {

class NavFeedback {
public:
    void apply_config(const NavConfig & cfg);
    void tick(uint32_t now_ms);
    void stop();

    void play_ble_linked();
    void play_mode_click();
    void play_turn_pre(uint8_t maneuver);
    void play_turn_imminent(uint8_t maneuver);
    void play_speed_camera();
    void play_off_route();
    void play_arrival();

    bool sound_enabled() const { return sound_enabled_; }
    bool haptic_enabled() const { return haptic_enabled_; }

private:
    struct ToneStep {
        uint16_t freq_hz;
        uint16_t dur_ms;
        uint16_t gap_ms;
    };
    struct VibStep {
        uint16_t dur_ms;
        uint16_t gap_ms;
        uint8_t strength;
    };

    void push_tone(uint16_t freq_hz, uint16_t dur_ms, uint16_t gap_ms);
    void push_vib(uint16_t dur_ms, uint16_t gap_ms, uint8_t strength);
    void clear_queues();

    static constexpr size_t kQueueCap = 12;
    ToneStep tone_q_[kQueueCap] = {};
    size_t tone_head_ = 0;
    size_t tone_tail_ = 0;
    bool tone_busy_ = false;
    uint32_t tone_next_ms_ = 0;

    VibStep vib_q_[kQueueCap] = {};
    size_t vib_head_ = 0;
    size_t vib_tail_ = 0;
    bool vib_on_ = false;
    bool vib_gap_ = false;
    uint16_t vib_pending_gap_ms_ = 0;
    uint32_t vib_next_ms_ = 0;

    bool sound_enabled_ = true;
    uint8_t speaker_volume_ = 128;
    bool haptic_enabled_ = true;
    uint8_t haptic_strength_ = 200;
};

}  // namespace ui
}  // namespace watch
