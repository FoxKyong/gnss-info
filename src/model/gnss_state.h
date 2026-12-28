/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Receiver state assembled from NMEA 0183 (4.1) sentences. Pure C++, no LVGL.
 */

#pragma once

#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <string>
#include <vector>

namespace model {

enum class GnssSystem : uint8_t {
    Gps = 0,
    Glonass,
    Galileo,
    BeiDou,
    Qzss,
    NavIC,
    Sbas,
    Unknown,
};

constexpr size_t kGnssSystemCount = 8;

const char* system_short_name(GnssSystem system);  // "GP", "GL", ...
const char* system_name(GnssSystem system);        // "GPS", "GLONASS", ...

constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();

// Signal slots per satellite (NMEA 4.1 signal id 0..15).
constexpr size_t kMaxSignals = 16;
constexpr int16_t kSignalAbsent = -2;  // signal not reported in GSV
constexpr int16_t kSignalNoSnr  = -1;  // reported but not tracked (empty SNR)

struct Satellite {
    GnssSystem system{GnssSystem::Unknown};
    int prn{0};
    int elevation{-1};  // degrees, -1 unknown
    int azimuth{-1};    // degrees, -1 unknown
    bool used{false};   // listed in GSA for its system
    std::array<int16_t, kMaxSignals> snr_by_signal{};  // dB-Hz or kSignal* markers
    uint64_t last_seen_ms{0};

    Satellite() { snr_by_signal.fill(kSignalAbsent); }

    // Best SNR over all signals, kSignalNoSnr when in view but untracked.
    int best_snr() const;
    bool has_any_signal() const;
};

enum class FixQuality : uint8_t {  // GGA field 6
    Invalid    = 0,
    Gps        = 1,
    Dgps       = 2,
    Pps        = 3,
    Rtk        = 4,
    FloatRtk   = 5,
    Estimated  = 6,
    Manual     = 7,
    Simulation = 8,
};

const char* fix_quality_name(FixQuality quality);

struct GnssState;
// About how far the position may be off, in metres (two thirds of the time it is
// closer): from GST, otherwise a rough guess from HDOP. NaN when neither is known.
double horizontal_error_m(const GnssState& state);

// NMEA 4.11 signal id per system, e.g. (Galileo, 7) -> "E1 B/C". nullptr if unknown.
// Signal id 0 means "all signals" (pre-4.10 receivers): returns "any".
const char* signal_name(GnssSystem system, int signal_id);

// RMC/GLL/VTG mode indicator letter, e.g. 'A' -> "Autonomous".
const char* mode_indicator_name(char mode);

// Conventional DOP rating: Ideal <1, Excellent <=2, Good <=5, Moderate <=10, Fair <=20, Poor.
const char* dop_rating(double dop);

struct NmeaStats {
    uint64_t sentences_ok{0};
    uint64_t checksum_errors{0};
    uint64_t malformed{0};       // no '$', bad fields
    uint64_t unsupported{0};     // valid but not interpreted
    uint64_t no_checksum{0};
    uint64_t bytes{0};
    uint64_t fixes{0};           // RMC/GGA epochs with valid position
    std::string last_sentence;   // e.g. "GNRMC"
    uint64_t last_sentence_ms{0};
    uint64_t first_sentence_ms{0};
    uint64_t first_fix_ms{0};    // monotonic time of first valid fix (0 = none)
};

struct GnssState {
    // --- time (UTC) ---
    bool time_valid{false};
    int hour{0}, minute{0};
    double second{0.0};
    bool date_valid{false};
    int year{0}, month{0}, day{0};
    int zda_zone_hours{0}, zda_zone_minutes{0};
    bool zda_seen{false};

    // --- position ---
    bool position_valid{false};
    double latitude{kNaN};   // degrees, + north
    double longitude{kNaN};  // degrees, + east
    double altitude_msl{kNaN};      // metres above mean sea level (GGA)
    double geoid_separation{kNaN};  // metres (GGA)
    FixQuality quality{FixQuality::Invalid};
    int fix_mode{1};          // GSA: 1 none, 2 = 2D, 3 = 3D
    char rmc_status{'V'};     // 'A' valid, 'V' warning
    char mode_indicator{'N'}; // RMC/GLL/VTG: A autonomous, D differential, E estimated, N none, ...
    char nav_status{0};       // RMC 4.1: S safe, C caution, U unsafe, V not valid
    int sats_used_gga{0};
    double dgps_age_s{kNaN};
    int dgps_station{-1};

    // --- motion ---
    double speed_kmh{kNaN};
    double course_deg{kNaN};      // true course over ground
    double magnetic_variation{kNaN};

    // --- dilution of precision ---
    double pdop{kNaN}, hdop{kNaN}, vdop{kNaN};

    // --- accuracy estimate (GST, if the receiver sends it) ---
    double sigma_lat_m{kNaN}, sigma_lon_m{kNaN}, sigma_alt_m{kNaN};
    double rms_residual{kNaN};

    // --- satellites in view ---
    std::vector<Satellite> satellites;

    // --- receiver messages ---
    std::string antenna_status;  // from TXT "ANTENNA OPEN/OK/SHORT", empty if unknown
    std::vector<std::string> receiver_texts;  // other TXT lines (unique, last 8)

    NmeaStats stats;
    uint64_t last_fix_ms{0};      // monotonic ms of last update with valid position
    uint64_t last_update_ms{0};   // monotonic ms of last accepted sentence

    bool has_fix() const;
    int satellites_in_view() const;
    int satellites_used() const;
    int satellites_in_view(GnssSystem system) const;
    int satellites_used(GnssSystem system) const;
    int satellites_tracked(GnssSystem system) const;  // SNR > 0
    double mean_snr(GnssSystem system, bool used_only) const;
    const char* fix_label() const;  // "NO FIX", "2D", "3D", "DGPS", "EST", ...
};

}  // namespace model
