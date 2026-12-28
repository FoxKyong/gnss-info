/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Course over ground for display. The receiver's course (RMC/VTG) comes
 * from the Doppler velocity: at walking speed its noise is a large part of
 * the speed, so the direction jumps by several degrees every second, and it
 * is meaningless when standing.
 *
 * CourseFilter averages the velocity vectors (not the angles, so 359° and
 * 1° give 0°), newer epochs weighted more, over a window that is long when
 * slow and short when fast,
 * and shows a course only while moving, with hysteresis so it does not
 * blink around one speed.
 */

#pragma once

#include "gnss_state.h"

#include <cstdint>
#include <deque>

namespace model {

class CourseFilter {
public:
    static constexpr double kShowKmh = 2.5;  // start showing a course at this speed
    static constexpr double kHideKmh = 1.5;  // hide it again below this speed
    static constexpr uint64_t kMaxGapMs = 3000;   // longer without a usable epoch: start over
    static constexpr uint64_t kMaxWindowMs = 5000;  // walking
    static constexpr uint64_t kMinWindowMs = 1000;  // fast: the latest epoch only
    static constexpr double kWindowKmhS = 25.0;     // window = 25 / speed (km/h) seconds, clamped

    // Call once per fix epoch (when stats.fixes grows).
    void update(const GnssState& state, uint64_t now_ms);
    void reset() { *this = CourseFilter{}; }

    bool valid() const { return moving_ && !samples_.empty(); }
    double course_deg() const { return valid() ? course_deg_ : kNaN; }

    static uint64_t window_ms(double speed_kmh);

private:
    struct Sample {
        uint64_t ms;
        double east;   // km/h
        double north;  // km/h
    };

    std::deque<Sample> samples_;
    bool moving_{false};
    double course_deg_{kNaN};
    uint64_t last_ms_{0};
};

}  // namespace model
