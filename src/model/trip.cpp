/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "trip.h"

#include "gnss_geo.h"

#include <algorithm>
#include <cmath>

namespace model {

void TripTracker::reset() {
    *this = TripTracker{};
}

double TripTracker::average_moving_kmh() const {
    if (stats_.moving_ms < 1000) {
        return kNaN;
    }
    return stats_.distance_m / (static_cast<double>(stats_.moving_ms) / 1000.0) * 3.6;
}

void TripTracker::update(const GnssState& s, uint64_t now_ms) {
    const bool usable = s.has_fix() && s.position_valid && s.quality != FixQuality::Estimated &&
                        !std::isnan(s.latitude) && !std::isnan(s.longitude) &&
                        (std::isnan(s.hdop) || s.hdop <= kMaxHdop);
    if (!usable) {
        ++stats_.rejected;
        last_ms_ = 0;  // a gap: the next epoch does not add moving time
        return;
    }
    ++stats_.epochs;

    if (!stats_.started) {
        stats_.started = true;
        stats_.start_ms = now_ms;
        stats_.start_lat = s.latitude;
        stats_.start_lon = s.longitude;
        last_lat_ = s.latitude;
        last_lon_ = s.longitude;
    }

    const double speed = std::isnan(s.speed_kmh) ? 0.0 : s.speed_kmh;
    const bool moving = speed >= kMovingKmh;
    if (moving) {
        const auto step = geodesic(last_lat_, last_lon_, s.latitude, s.longitude);
        if (!std::isnan(step.distance_m)) {
            stats_.distance_m += step.distance_m;
        }
        last_lat_ = s.latitude;
        last_lon_ = s.longitude;
        stats_.max_speed_kmh = std::max(stats_.max_speed_kmh, speed);
        if (last_ms_ != 0 && now_ms > last_ms_ && now_ms - last_ms_ <= kMaxGapMs) {
            stats_.moving_ms += now_ms - last_ms_;
        }
    }
    last_ms_ = now_ms;

    const auto from_start = geodesic(stats_.start_lat, stats_.start_lon, s.latitude, s.longitude);
    if (!std::isnan(from_start.distance_m)) {
        stats_.max_from_start_m = std::max(stats_.max_from_start_m, from_start.distance_m);
    }

    // Altitude only from 3D fixes.
    if (s.fix_mode == 3 && !std::isnan(s.altitude_msl)) {
        const double alt = s.altitude_msl;
        stats_.alt_min = std::isnan(stats_.alt_min) ? alt : std::min(stats_.alt_min, alt);
        stats_.alt_max = std::isnan(stats_.alt_max) ? alt : std::max(stats_.alt_max, alt);
        if (std::isnan(alt_ref_)) {
            alt_ref_ = alt;
        }
        else if (alt >= alt_ref_ + kAltHysteresisM) {
            stats_.ascent_m += alt - alt_ref_;
            alt_ref_ = alt;
        }
        else if (alt <= alt_ref_ - kAltHysteresisM) {
            stats_.descent_m += alt_ref_ - alt;
            alt_ref_ = alt;
        }
    }
}

}  // namespace model
