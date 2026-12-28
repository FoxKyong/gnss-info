/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Geodesy and GPS time checks. UTM/MGRS references from PROJ 9 (pyproj) and
 * the mgrs package; geodesics from GeographicLib.
 */

#include "casic.h"
#include "gnss_geo.h"
#include "trip.h"

#include <cmath>
#include <cstdio>
#include <string>

namespace {

int checks = 0;
int failures = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        ++checks;                                                                \
        if (!(cond)) {                                                           \
            ++failures;                                                          \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);          \
        }                                                                        \
    } while (0)

struct UtmCase {
    double lat, lon;
    int zone;
    char band;
    double easting, northing;
    const char* mgrs;
};

// mgrs strings in spaced form "33U VR 58601 48519".
const UtmCase kCases[] = {
    {50.0875, 14.4213, 33, 'U', 458601.709, 5548519.788, "33U VR 58601 48519"},
    {-33.8568, 151.2153, 56, 'H', 334900.570, 6252288.753, "56H LH 34900 52288"},
    {60.0, 5.5, 32, 'V', 304838.827, 6656575.859, "32V LM 04838 56575"},     // Norway exception
    {78.2, 15.6, 33, 'X', 513696.945, 8680760.053, "33X WG 13696 80760"},    // Svalbard
    {0.5, -78.5, 17, 'N', 778265.778, 55318.040, "17N QA 78265 55318"},
    {51.5, -0.1278, 30, 'U', 699348.541, 5709341.011, "30U XC 99348 09341"},
    {-79.9, -170.0, 2, 'C', 519576.611, 1129407.483, "2C NS 19576 29407"},
    {83.9, 30.0, 35, 'X', 535575.680, 9317856.466, "35X NP 35575 17856"},
    {56.0, 3.0, 32, 'V', 126049.971, 6222336.335, "32V JH 26049 22336"},     // Norway, west edge
    {72.0, 8.9, 31, 'X', 703202.509, 7998893.257, "31X GV 03202 98893"},
    {72.0, 9.1, 33, 'X', 296797.491, 7998893.257, "33X TV 96797 98893"},
    {-0.0001, 0.0001, 31, 'M', 166032.586, 9999988.932, "31M AV 66032 99988"},
};

void test_utm_mgrs() {
    for (const auto& c : kCases) {
        const auto utm = model::to_utm(c.lat, c.lon);
        CHECK(utm.valid);
        CHECK(utm.zone == c.zone);
        CHECK(utm.band == c.band);
        CHECK(std::fabs(utm.easting - c.easting) < 0.005);
        CHECK(std::fabs(utm.northing - c.northing) < 0.005);
        const std::string mgrs = model::format_mgrs(c.lat, c.lon, 5);
        CHECK(mgrs == c.mgrs);
        if (mgrs != c.mgrs) {
            std::printf("  mgrs %s, expected %s\n", mgrs.c_str(), c.mgrs);
        }
        if (std::fabs(utm.easting - c.easting) >= 0.005 || std::fabs(utm.northing - c.northing) >= 0.005) {
            std::printf("  utm %.3f %.3f, expected %.3f %.3f\n", utm.easting, utm.northing, c.easting, c.northing);
        }
    }
    CHECK(model::format_utm(model::to_utm(50.0875, 14.4213)) == "33U 458601 5548519");
    CHECK(model::format_mgrs(50.0875, 14.4213, 3) == "33U VR 586 485");
    CHECK(!model::to_utm(85.0, 10.0).valid);
    CHECK(!model::to_utm(std::nan(""), 10.0).valid);
    CHECK(model::format_mgrs(-81.0, 0.0) == "--");
}

void test_geodesic() {
    auto g = model::geodesic(50.0875, 14.4213, 50.0880, 14.4230);
    CHECK(std::fabs(g.distance_m - 133.77002282519808) < 0.001);
    CHECK(std::fabs(g.initial_bearing_deg - 65.43256063641307) < 1e-5);
    g = model::geodesic(50.0875, 14.4213, 49.1951, 16.6068);
    CHECK(std::fabs(g.distance_m - 186453.60119041213) < 0.001);
    CHECK(std::fabs(g.initial_bearing_deg - 121.32455280681748) < 1e-5);
    g = model::geodesic(50.0, 14.0, 50.0, 14.0);
    CHECK(g.distance_m == 0.0);
    g = model::geodesic(0.0, 0.0, 0.5, 179.7);  // nearly antipodal: must not hang or NaN
    CHECK(!std::isnan(g.distance_m) && g.distance_m > 1.9e7);
}

void test_time() {
    CHECK(model::day_of_year(2026, 12, 10) == 344);
    CHECK(model::day_of_year(2020, 12, 31) == 366);
    CHECK(model::iso_week(2026, 12, 10) == 50);
    CHECK(model::iso_week(2021, 1, 3) == 53);
    CHECK(model::iso_week(2024, 12, 30) == 1);
    CHECK(model::iso_week(2020, 12, 31) == 53);
    auto t = model::gps_time_from_utc(2026, 12, 10, 23, 0, 35.0);
    CHECK(t.week == 2448);
    CHECK(std::fabs(t.time_of_week - 428453.0) < 1e-6);
    t = model::gps_time_from_utc(2017, 1, 1, 0, 0, 0.0);
    CHECK(t.week == 1930 && std::fabs(t.time_of_week - 18.0) < 1e-6);
    CHECK(model::days_from_civil(1970, 1, 1) == 0);
}


void test_codes() {
    struct Case {
        double lat, lon;
        const char* plus;
        const char* hash;
    };
    // References: openlocationcode (Google) and pygeohash.
    const Case cases[] = {
        {50.0875, 14.4213, "9F2P3CQC+2G3", "u2fkbnjkb"},
        {-33.8568, 151.2153, "4RRH46V8+74M", "r3gx2ux9g"},
        {0.5, -78.5, "67G3GG22+222", "d204ven09"},
        {51.5, -0.1278, "9C3XGV2C+2V4", "gcpuvp6cn"},
        {89.99999, 179.99999, "CVXXXXXX+XXX", "zzzzzzzzz"},
        {-90, -180, "22222222+222", "000000000"},
        {47.0000625, 8.0000625, "8FVC2222+22G", "u0meqh17n"},
    };
    for (const auto& c : cases) {
        const auto plus = model::plus_code(c.lat, c.lon);
        const auto hash = model::geohash(c.lat, c.lon, 9);
        CHECK(plus == c.plus);
        CHECK(hash == c.hash);
        if (plus != c.plus || hash != c.hash) {
            std::printf("  %f %f: %s %s, expected %s %s\n", c.lat, c.lon, plus.c_str(), hash.c_str(), c.plus, c.hash);
        }
    }
    CHECK(model::plus_code(std::nan(""), 1.0) == "--");
}

void test_casic() {
    // Examples from the CASIC specification.
    CHECK(model::nmea_sentence("PCAS00") == "$PCAS00*01\r\n");
    CHECK(model::nmea_sentence("PCAS03,1,1,1,1,1,1,1,1,0,0,,,1,1,,,,1") == "$PCAS03,1,1,1,1,1,1,1,1,0,0,,,1,1,,,,1*33\r\n");
    const auto cmd = model::casic_enable_satellite_sentences();
    // 18 fields after the address: only GSA (3rd) and GSV (4th) set.
    CHECK(cmd.rfind("$PCAS03,,,1,1,,,,,,,,,,,,,,*", 0) == 0);
    int commas = 0;
    for (char c : cmd) commas += c == ',';
    CHECK(commas == 18);
    CHECK(cmd.find("PCAS00") == std::string::npos);
}

model::GnssState fix_at(double lat, double lon, double speed, double alt, double hdop = 1.0) {
    model::GnssState s;
    s.position_valid = true;
    s.quality = model::FixQuality::Gps;
    s.fix_mode = 3;
    s.latitude = lat;
    s.longitude = lon;
    s.speed_kmh = speed;
    s.altitude_msl = alt;
    s.hdop = hdop;
    return s;
}

void test_trip() {
    model::TripTracker trip;
    uint64_t t = 1000;
    // Standing with jitter: no distance, no moving time.
    for (int i = 0; i < 10; ++i, t += 1000) {
        trip.update(fix_at(50.0 + (i % 2) * 0.00003, 14.0, 0.3, 200.0 + (i % 3)), t);
    }
    CHECK(trip.stats().started);
    CHECK(trip.stats().distance_m == 0.0);
    CHECK(trip.stats().moving_ms == 0);
    CHECK(trip.stats().ascent_m == 0.0);
    // Walk north 10 epochs of ~1.4 m/s (0.0000126 deg lat ~ 1.4 m), climbing 1 m per epoch.
    double lat = 50.0;
    for (int i = 1; i <= 10; ++i, t += 1000) {
        lat += 0.0000126;
        trip.update(fix_at(lat, 14.0, 5.0, 200.0 + i), t);
    }
    const auto& st = trip.stats();
    const double expected = model::geodesic(50.0, 14.0, lat, 14.0).distance_m;
    CHECK(std::fabs(st.distance_m - expected) < 0.01);
    CHECK(st.moving_ms == 10000);
    CHECK(std::fabs(st.max_speed_kmh - 5.0) < 1e-9);
    CHECK(std::fabs(trip.average_moving_kmh() - expected / 10.0 * 3.6) < 1e-6);
    CHECK(std::fabs(st.ascent_m - 10.0) < 1e-9);  // 200 -> 210 in 5 m steps
    CHECK(st.alt_min == 200.0 && st.alt_max == 210.0);
    // Estimated and poor fixes are rejected; a gap does not count as moving time.
    auto est = fix_at(lat + 0.001, 14.0, 5.0, 210.0);
    est.quality = model::FixQuality::Estimated;
    trip.update(est, t);
    t += 1000;
    trip.update(fix_at(lat + 0.001, 14.0, 5.0, 210.0, 15.0), t);
    t += 1000;
    CHECK(trip.stats().rejected == 2);
    CHECK(trip.stats().moving_ms == 10000);
    trip.update(fix_at(lat + 0.0000126, 14.0, 5.0, 210.0), t);
    CHECK(trip.stats().moving_ms == 10000);  // first epoch after the gap adds no time
    CHECK(trip.stats().max_from_start_m > expected);
    trip.reset();
    CHECK(!trip.stats().started && trip.stats().distance_m == 0.0);
}

}  // namespace

int main() {
    test_utm_mgrs();
    test_geodesic();
    test_time();
    test_trip();
    test_codes();
    test_casic();
    std::printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
