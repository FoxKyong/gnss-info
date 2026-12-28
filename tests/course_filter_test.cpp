// SPDX-License-Identifier: GPL-3.0-or-later
// CourseFilter: smoothing, hysteresis, gaps, wrap-around at north.

#include "course_filter.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <random>
#include <vector>

namespace {

int checks = 0;
int failures = 0;

#define CHECK(cond)                                                                \
    do {                                                                           \
        ++checks;                                                                  \
        if (!(cond)) {                                                             \
            ++failures;                                                            \
            std::fprintf(stderr, "%s:%d: CHECK(%s)\n", __FILE__, __LINE__, #cond); \
        }                                                                          \
    } while (0)

using model::CourseFilter;
using model::GnssState;

GnssState epoch(double speed_kmh, double course_deg) {
    GnssState s;
    s.position_valid = true;
    s.quality = model::FixQuality::Gps;
    s.latitude = 50.0;
    s.longitude = 14.0;
    s.speed_kmh = speed_kmh;
    s.course_deg = course_deg;
    return s;
}

double angle_diff(double a, double b) {
    return std::fabs(std::remainder(a - b, 360.0));
}

void test_window() {
    CHECK(CourseFilter::window_ms(0.0) == 5000);
    CHECK(CourseFilter::window_ms(5.0) == 5000);
    CHECK(CourseFilter::window_ms(10.0) == 2500);
    CHECK(CourseFilter::window_ms(25.0) == 1000);
    CHECK(CourseFilter::window_ms(100.0) == 1000);
}

void test_hysteresis() {
    CourseFilter f;
    f.update(epoch(2.0, 90.0), 1000);
    CHECK(!f.valid());
    CHECK(std::isnan(f.course_deg()));
    f.update(epoch(2.6, 90.0), 2000);
    CHECK(f.valid());
    CHECK(angle_diff(f.course_deg(), 90.0) < 0.01);
    f.update(epoch(1.6, 90.0), 3000);  // between the thresholds: still moving
    CHECK(f.valid());
    f.update(epoch(1.4, 90.0), 4000);
    CHECK(!f.valid());
    f.update(epoch(2.0, 90.0), 5000);  // must reach 2.5 again
    CHECK(!f.valid());
}

void test_wrap_around_north() {
    CourseFilter f;
    f.update(epoch(5.0, 359.0), 1000);
    f.update(epoch(5.0, 1.0), 2000);
    CHECK(angle_diff(f.course_deg(), 0.0) < 0.5);  // weights 1 and 2: about 0.3°, shown as 0°
    CHECK(f.course_deg() >= 0.0 && f.course_deg() < 360.0);
    f.update(epoch(5.0, 357.0), 3000);
    f.update(epoch(5.0, 357.0), 4000);
    CHECK(f.course_deg() > 357.0 && f.course_deg() < 359.5);
}

void test_gap_and_no_fix() {
    CourseFilter f;
    f.update(epoch(5.0, 90.0), 1000);
    f.update(epoch(5.0, 90.0), 2000);
    GnssState lost;  // no fix: ignored, but the time runs
    f.update(lost, 3000);
    f.update(epoch(5.0, 180.0), 6000);  // 4 s since the last usable epoch: start over
    CHECK(angle_diff(f.course_deg(), 180.0) < 0.01);

    CourseFilter g;
    g.update(epoch(5.0, 90.0), 1000);
    GnssState no_course = epoch(5.0, model::kNaN);
    g.update(no_course, 2000);
    CHECK(angle_diff(g.course_deg(), 90.0) < 0.01);

    g.reset();
    CHECK(!g.valid());
}

// The AT6668 leaves the course empty below 1.8 km/h, so a stop is a run of
// fixes with a speed but no course: the course must not stay on screen.
void test_stop_without_course() {
    CourseFilter f;
    f.update(epoch(3.0, 90.0), 1000);
    f.update(epoch(1.7, model::kNaN), 2000);  // slowing down: kept
    f.update(epoch(1.7, model::kNaN), 3000);
    f.update(epoch(1.7, model::kNaN), 4000);
    CHECK(f.valid());
    f.update(epoch(1.7, model::kNaN), 5000);  // 4 s without a course: standing
    CHECK(!f.valid());
    f.update(epoch(1.9, 100.0), 6000);  // walking slowly on: needs 2.5 again
    CHECK(!f.valid());
    f.update(epoch(2.6, 100.0), 7000);
    CHECK(f.valid());
    CHECK(angle_diff(f.course_deg(), 100.0) < 0.01);  // nothing left from before the stop

    CourseFilter g;
    g.update(epoch(3.0, 90.0), 1000);
    g.update(epoch(0.4, model::kNaN), 2000);  // clearly standing: at once
    CHECK(!g.valid());
}

void test_fast_follows_receiver() {
    // Car: window 1 s, the shown course is the receiver's.
    CourseFilter f;
    f.update(epoch(50.0, 10.0), 1000);
    f.update(epoch(50.0, 20.0), 2000);
    CHECK(angle_diff(f.course_deg(), 20.0) < 0.01);
}

// Walking north-east at 4.5 km/h with Doppler noise: how much does the shown
// course move from second to second, raw and filtered, and how fast does a
// 90° turn show?
void test_walking_noise() {
    std::mt19937 rng(42);
    std::normal_distribution<double> noise(0.0, 0.25 * 3.6);  // 0.25 m/s per axis, in km/h
    CourseFilter f;
    const double true_course = 45.0;
    const double speed = 4.5;
    double raw_jump = 0.0, filtered_jump = 0.0, raw_err = 0.0, filtered_err = 0.0;
    double prev_raw = model::kNaN, prev_filtered = model::kNaN;
    int n = 0;
    for (int t = 0; t < 300; ++t) {
        const double a = true_course * M_PI / 180.0;
        const double e = speed * std::sin(a) + noise(rng);
        const double nn = speed * std::cos(a) + noise(rng);
        const double v = std::hypot(e, nn);
        double c = std::atan2(e, nn) * 180.0 / M_PI;
        if (c < 0) c += 360.0;
        f.update(epoch(v, c), 1000 + static_cast<uint64_t>(t) * 1000);
        if (t >= 10) {
            raw_jump += angle_diff(c, prev_raw);
            filtered_jump += angle_diff(f.course_deg(), prev_filtered);
            raw_err += angle_diff(c, true_course);
            filtered_err += angle_diff(f.course_deg(), true_course);
            ++n;
        }
        prev_raw = c;
        prev_filtered = f.course_deg();
    }
    raw_jump /= n;
    filtered_jump /= n;
    raw_err /= n;
    filtered_err /= n;
    std::printf("walking 4.5 km/h, noise 0.25 m/s: mean jump per second raw %.1f° filtered %.1f°, "
                "mean error raw %.1f° filtered %.1f°\n",
                raw_jump, filtered_jump, raw_err, filtered_err);
    CHECK(filtered_jump < raw_jump / 3.0);
    CHECK(filtered_err < raw_err / 1.5);

    // Clean 90° turn: seconds until the shown course is within 10° of the new one.
    CourseFilter turn;
    uint64_t t = 1000;
    for (int i = 0; i < 10; ++i, t += 1000) {
        turn.update(epoch(speed, 0.0), t);
    }
    int seconds = 0;
    while (angle_diff(turn.course_deg(), 90.0) > 10.0 && seconds < 20) {
        turn.update(epoch(speed, 90.0), t);
        t += 1000;
        ++seconds;
    }
    std::printf("90° turn at 4.5 km/h: within 10° after %d s\n", seconds);
    CHECK(seconds <= 4);
}

}  // namespace

int main() {
    test_window();
    test_hysteresis();
    test_wrap_around_north();
    test_gap_and_no_fix();
    test_stop_without_course();
    test_fast_follows_receiver();
    test_walking_noise();
    std::printf("course_filter: %d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
