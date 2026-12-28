/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Geodesy and time helpers on WGS84: UTM/MGRS grid references (Krüger
 * series, mm accuracy), geodesic distance and bearing (Vincenty), GPS
 * week/time of week. Pure C++, no LVGL.
 */

#pragma once

#include <cstdint>
#include <string>

namespace model {

struct Utm {
    bool valid{false};  // false outside 80°S..84°N or for NaN input
    int zone{0};        // 1..60, with the Norway/Svalbard exceptions
    char band{'?'};     // latitude band C..X
    bool north{true};
    double easting{0.0};
    double northing{0.0};
};

Utm to_utm(double latitude, double longitude);

// "33U 458601 5548519" (metres, truncated), or kUnknown.
std::string format_utm(const Utm& utm);

// "33U VR 58601 48519" with digits per axis 1..5 (5 = 1 m), or kUnknown.
std::string format_mgrs(double latitude, double longitude, int digits = 5);

// Open Location Code ("Plus Code"), 11 digits (~3 x 3 m): "9F2P3CQC+2G3".
std::string plus_code(double latitude, double longitude);

// Geohash, base32, 1..12 characters (9 = ~5 m): "u2fkbnjkb".
std::string geohash(double latitude, double longitude, int characters = 9);

// Geodesic on WGS84 (Vincenty inverse). Distance in metres, initial bearing
// in degrees 0..360. Falls back to a spherical result if it does not converge
// (nearly antipodal points). NaN on NaN input.
struct Geodesic {
    double distance_m;
    double initial_bearing_deg;
};
Geodesic geodesic(double lat1, double lon1, double lat2, double lon2);

// Leap seconds GPS - UTC. 18 s since 2017-01-01; no change announced by IERS
// (Bulletin C) as of this writing. GPS time in NMEA is not broadcast, so this
// is a constant here.
constexpr int kGpsUtcLeapSeconds = 18;

// Days since 1970-01-01 for a proleptic Gregorian date.
int64_t days_from_civil(int year, int month, int day);
int day_of_year(int year, int month, int day);

struct GpsTime {
    int week{0};            // full week number since 1980-01-06 (not mod 1024)
    double time_of_week{0}; // seconds
};
GpsTime gps_time_from_utc(int year, int month, int day, int hour, int minute, double second);

// ISO 8601 week number (1..53).
int iso_week(int year, int month, int day);

}  // namespace model
