/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Trip computer fed once per fix epoch: distance, moving time, speeds,
 * ascent/descent, start point. Stationary jitter is ignored: distance only
 * grows while the receiver reports movement.
 */

#pragma once

#include "gnss_state.h"

#include <cstdint>

namespace model {

struct TripStats {
    bool started{false};
    uint64_t start_ms{0};
    double start_lat{kNaN}, start_lon{kNaN};
    double distance_m{0.0};
    uint64_t moving_ms{0};
    double max_speed_kmh{0.0};
    double alt_min{kNaN}, alt_max{kNaN};
    double ascent_m{0.0}, descent_m{0.0};
    double max_from_start_m{0.0};
    uint64_t epochs{0};      // fix epochs used
    uint64_t rejected{0};    // fix epochs skipped (estimated, 2D for altitude, poor HDOP)
};

class TripTracker {
public:
    static constexpr double kMovingKmh = 2.0;      // below: standing, no distance
    static constexpr double kMaxHdop = 10.0;       // worse epochs are not used
    static constexpr double kAltHysteresisM = 5.0; // ascent/descent dead band
    static constexpr uint64_t kMaxGapMs = 5000;    // longer gaps do not count as moving time

    // Call once per epoch with a new fix (e.g. when stats.fixes increases).
    void update(const GnssState& state, uint64_t now_ms);
    void reset();

    const TripStats& stats() const { return stats_; }
    double average_moving_kmh() const;

private:
    TripStats stats_;
    double last_lat_{kNaN}, last_lon_{kNaN};
    uint64_t last_ms_{0};
    double alt_ref_{kNaN};
};

}  // namespace model
