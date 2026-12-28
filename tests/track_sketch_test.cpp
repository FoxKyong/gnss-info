// SPDX-License-Identifier: GPL-3.0-or-later
// Track sketch: projection, spacing, gaps, bounded memory, view and scale bar.

#include "gnss_geo.h"
#include "track_sketch.h"

#include <cmath>
#include <cstdio>

using namespace model;

namespace {

int checks = 0;
int failures = 0;

#define CHECK(cond)                                                       \
    do {                                                                  \
        ++checks;                                                         \
        if (!(cond)) {                                                    \
            ++failures;                                                   \
            std::fprintf(stderr, "%s:%d: CHECK(%s)\n", __FILE__, __LINE__, #cond); \
        }                                                                 \
    } while (0)

GnssState fix(double lat, double lon, double speed = 5.0) {
    GnssState s;
    s.position_valid = true;
    s.quality = FixQuality::Gps;
    s.rmc_status = 'A';
    s.mode_indicator = 'A';
    s.fix_mode = 3;
    s.latitude = lat;
    s.longitude = lon;
    s.speed_kmh = speed;
    s.hdop = 1.0;
    return s;
}

void test_projection() {
    // Distances agree with the geodesic, also far north, south and at 180°.
    const double starts[][2] = {{50.0, 14.0}, {-33.0, 151.0}, {69.0, 18.0}, {10.0, 179.995}};
    for (const auto& a : starts) {
        for (const auto& d : {std::pair{0.01, 0.0}, std::pair{0.0, 0.01}, std::pair{-0.008, 0.006}}) {
            double lon = a[1] + d.second;
            if (lon > 180.0) lon -= 360.0;
            TrackSketch t;
            t.update(fix(a[0], a[1]), 1000);
            t.update(fix(a[0] + d.first, lon), 2000);
            CHECK(t.points().size() == 2);
            const double metres = geodesic(a[0], a[1], a[0] + d.first, lon).distance_m;
            CHECK(std::fabs(std::hypot(t.position().x, t.position().y) - metres) < metres * 0.001);
            CHECK((t.position().x > 0) == (d.second > 0) || d.second == 0.0);
            CHECK((t.position().y > 0) == (d.first > 0) || d.first == 0.0);
        }
    }
}

void test_spacing_and_standing() {
    TrackSketch t;
    CHECK(!t.has_position());
    t.update(fix(50.0, 14.0), 1000);
    CHECK(t.has_position() && t.points().size() == 1 && t.points()[0].starts_segment);
    t.update(fix(50.00001, 14.0), 2000);  // 1.1 m: too close for a point
    CHECK(t.points().size() == 1 && t.position().y > 1.0f);
    t.update(fix(50.0001, 14.0, 0.5), 3000);  // 11 m, but standing (drift)
    CHECK(t.points().size() == 1);
    t.update(fix(50.0001, 14.0), 4000);
    CHECK(t.points().size() == 2 && !t.points()[1].starts_segment);

    auto poor = fix(50.001, 14.0);
    poor.hdop = 30.0;
    const auto version = t.version();
    t.update(poor, 5000);  // not usable
    CHECK(t.points().size() == 2 && t.version() == version);

    t.reset();
    CHECK(t.points().empty() && !t.has_position() && t.version() != version);
}

void test_errors() {
    auto s = fix(50.0, 14.0);
    CHECK(horizontal_error_m(s) == 5.0);
    s.quality = FixQuality::Dgps;
    CHECK(horizontal_error_m(s) == 3.0);
    s.sigma_lat_m = 3.0;
    s.sigma_lon_m = 4.0;
    CHECK(horizontal_error_m(s) == 5.0);
    CHECK(std::isnan(horizontal_error_m(GnssState{})));

    // Standing: the start follows the better fixes, the drift draws nothing.
    TrackSketch t;
    auto a = fix(50.0, 14.0, 0.0);
    a.hdop = 2.6;
    t.update(a, 1000);
    auto b = fix(50.0002, 14.0, 0.0);  // 22 m away
    t.update(b, 2000);
    CHECK(t.points().size() == 1 && t.points()[0].y > 20.0f && t.points()[0].starts_segment && t.joined());
    t.update(fix(50.0004, 14.0, 0.0), 3000);  // not better
    CHECK(t.points().size() == 1 && t.points()[0].y < 25.0f && !t.joined());
    // A poor fix moves the position only.
    auto c = fix(50.001, 14.0);
    c.hdop = 5.6;
    t.update(c, 4000);
    CHECK(t.points().size() == 1 && !t.joined() && t.position().y > 100.0f);
    t.update(fix(50.0003, 14.0), 5000);
    CHECK(t.points().size() == 2 && !t.points()[1].starts_segment && t.joined());
    // Poor for longer than a gap: not connected.
    for (uint64_t now = 6000; now <= 12000; now += 1000) t.update(c, now);
    t.update(fix(50.0006, 14.0), 13000);
    CHECK(t.points().size() == 3 && t.points()[2].starts_segment);
    // Recorded part.
    t.update(fix(50.0007, 14.0), 14000, true);
    t.update(fix(50.0008, 14.0), 15000);
    CHECK(t.points().size() == 5 && t.points()[3].recorded && !t.points()[4].recorded && !t.points()[2].recorded);
}

void test_gap() {
    TrackSketch t;
    t.update(fix(50.0, 14.0), 1000);
    t.update(fix(50.001, 14.0), 2000);
    t.update(fix(50.002, 14.0), 7000);  // exactly 5 s: still connected, as in the GPX
    CHECK(t.points().size() == 3 && !t.points()[2].starts_segment);
    t.update(fix(50.003, 14.0), 13000);
    CHECK(t.points().size() == 4 && t.points()[3].starts_segment);
}

void test_bounded() {
    TrackSketch t;
    uint64_t now = 1000;
    for (int i = 0; i < 50000; ++i, now += 1000) {
        t.update(fix(50.0 + i * 0.00004, 14.0), now);  // 4.4 m steps
    }
    CHECK(t.points().size() <= TrackSketch::kMaxPoints);
    CHECK(t.points().size() > TrackSketch::kMaxPoints / 4);
    CHECK(t.points().front().x == 0.0f && t.points().front().y == 0.0f);  // the start stays
    CHECK(t.spacing_m() > TrackSketch::kMinSpacingM);
    float largest = 0.0f;
    for (size_t i = 1; i < t.points().size(); ++i) {
        CHECK(!t.points()[i].starts_segment && t.points()[i].y > t.points()[i - 1].y);
        largest = std::max(largest, t.points()[i].y - t.points()[i - 1].y);
    }
    CHECK(largest < 3.0 * t.spacing_m());  // no hole anywhere

    // Nothing but gaps: still bounded.
    TrackSketch gaps;
    for (int i = 0; i < 10000; ++i, now += 10000) {
        gaps.update(fix(50.0 + i * 0.0001, 14.0), now);
    }
    CHECK(gaps.points().size() <= TrackSketch::kMaxPoints && gaps.points().front().starts_segment);
}

void test_view() {
    TrackSketch t;
    t.update(fix(50.0, 14.0), 1000);
    auto v = fit_sketch(t, 200, 130, 10);
    CHECK(std::fabs(v.metres_per_px - 60.0 / 110.0) < 1e-9);  // standing: 60 m across
    CHECK(v.px(0, 200) == 100 && v.py(0, 130) == 65);

    t.update(fix(50.01, 14.03), 2000);
    v = fit_sketch(t, 200, 130, 10);
    for (const auto& p : t.points()) {
        CHECK(v.px(p.x, 200) >= 9 && v.px(p.x, 200) <= 191);
        CHECK(v.py(p.y, 130) >= 9 && v.py(p.y, 130) <= 121);
    }
    CHECK(v.px(t.position().x, 200) > v.px(0, 200));    // east is right
    CHECK(v.py(t.position().y, 130) < v.py(0, 130));    // north is up

    CHECK(scale_bar_metres(1.0, 60) == 50.0);
    CHECK(scale_bar_metres(0.5, 60) == 20.0);
    CHECK(scale_bar_metres(1.8, 60) == 100.0);
    CHECK(scale_bar_metres(100.0, 60) == 5000.0);
    CHECK(scale_bar_metres(0.0, 60) == 0.0);
}

}  // namespace

int main() {
    test_projection();
    test_spacing_and_standing();
    test_errors();
    test_gap();
    test_bounded();
    test_view();
    std::printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
