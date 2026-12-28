/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "course_filter.h"

#include <algorithm>
#include <cmath>

namespace model {
namespace {

constexpr double kDegToRad = M_PI / 180.0;

}  // namespace

uint64_t CourseFilter::window_ms(double speed_kmh) {
    if (!(speed_kmh > 0.0)) {
        return kMaxWindowMs;
    }
    const double ms = kWindowKmhS / speed_kmh * 1000.0;
    return static_cast<uint64_t>(std::clamp(ms, static_cast<double>(kMinWindowMs), static_cast<double>(kMaxWindowMs)));
}

void CourseFilter::update(const GnssState& s, uint64_t now_ms) {
    if (!s.has_fix() || std::isnan(s.speed_kmh)) {
        return;  // no fix: a long run of these becomes a gap below
    }
    if (std::isnan(s.course_deg)) {
        // The receiver gives no course when nearly standing (the AT6668 below
        // 1.8 km/h). Keep the course over a short slowdown, hide it when the
        // speed is low or no course came for longer than a gap. Without this
        // a stop kept showing the last course until walking on.
        if (s.speed_kmh < kHideKmh || (last_ms_ != 0 && now_ms - last_ms_ > kMaxGapMs)) {
            samples_.clear();
            moving_ = false;
        }
        return;
    }
    if (last_ms_ != 0 && now_ms - last_ms_ > kMaxGapMs) {
        samples_.clear();
        moving_ = false;
    }
    last_ms_ = now_ms;

    // Hysteresis on the receiver's speed.
    if (!moving_ && s.speed_kmh >= kShowKmh) {
        moving_ = true;
    }
    else if (moving_ && s.speed_kmh < kHideKmh) {
        moving_ = false;
    }
    if (!moving_) {
        samples_.clear();
        return;
    }

    const double a = s.course_deg * kDegToRad;
    samples_.push_back({now_ms, s.speed_kmh * std::sin(a), s.speed_kmh * std::cos(a)});

    // Keep the samples inside the window for the current speed. The epoch
    // just added always stays; "1 s" at 1 Hz means only that one.
    const uint64_t window = window_ms(s.speed_kmh);
    while (samples_.size() > 1 && now_ms - samples_.front().ms >= window) {
        samples_.pop_front();
    }

    // Mean velocity vector: slower epochs weigh less, being noisier in
    // direction, and newer epochs weigh more (linearly), so a turn shows
    // sooner than with a plain average.
    double east = 0.0;
    double north = 0.0;
    double weight = 1.0;
    for (const auto& sample : samples_) {
        east += weight * sample.east;
        north += weight * sample.north;
        weight += 1.0;
    }
    double deg = std::atan2(east, north) / kDegToRad;
    if (deg < 0.0) {
        deg += 360.0;
    }
    if (deg >= 359.5) {
        deg = 0.0;  // shown rounded to whole degrees: "0°", never "360°"
    }
    course_deg_ = deg;
}

}  // namespace model
