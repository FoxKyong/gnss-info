// SPDX-License-Identifier: GPL-3.0-or-later
// Magnetic model against NOAA's test values, tilt-corrected heading, magnetometer calibration.

#include "compass.h"
#include "geomagnetic.h"

#include <cmath>
#include <cstdio>
#include <random>
#include <string>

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

constexpr double kRad = 3.14159265358979323846 / 180.0;

double angle_between(double a, double b) { return std::fabs(std::remainder(a - b, 360.0)); }

struct WmmValue {
    double year, altitude_km, latitude, longitude, declination, inclination, strength_nt;
};
constexpr WmmValue kWmmValues[] = {
#include "wmm2025_test_values.inc"
};

void test_wmm() {
    CHECK(sizeof(kWmmValues) / sizeof(kWmmValues[0]) == 100);
    for (const auto& t : kWmmValues) {
        const auto f = magnetic_field(t.latitude, t.longitude, t.altitude_km * 1000.0, t.year);
        // The file gives the angles with two decimals and F with six.
        CHECK(angle_between(f.declination_deg, t.declination) <= 0.0051);
        CHECK(std::fabs(f.inclination_deg - t.inclination) <= 0.0051);
        CHECK(std::fabs(f.strength_ut * 1000.0 - t.strength_nt) < 0.01);
    }
    CHECK(std::fabs(decimal_year(2025, 1, 1) - 2025.0) < 1e-9);
    CHECK(std::fabs(decimal_year(2028, 7, 1) - (2028.0 + 182.0 / 366.0)) < 1e-9);
    CHECK(std::isfinite(magnetic_field(90.0, 0.0, 0.0, 2026.0).declination_deg));
}

// The device turned to a heading, then its top edge raised (pitch), then rolled:
// what the sensors read. World: x east, y north, z up.
struct Attitude {
    Vec3 right, top, out;
};
Vec3 add(const Vec3& a, double ka, const Vec3& b, double kb) {
    return {a.x * ka + b.x * kb, a.y * ka + b.y * kb, a.z * ka + b.z * kb};
}
Attitude attitude(double heading, double pitch, double roll) {
    const Vec3 right{std::cos(heading * kRad), -std::sin(heading * kRad), 0};
    const Vec3 ahead{std::sin(heading * kRad), std::cos(heading * kRad), 0};
    const Vec3 up{0, 0, 1};
    const Vec3 top = add(ahead, std::cos(pitch * kRad), up, std::sin(pitch * kRad));
    const Vec3 out = add(up, std::cos(pitch * kRad), ahead, -std::sin(pitch * kRad));
    return {add(right, std::cos(roll * kRad), out, std::sin(roll * kRad)), top,
            add(out, std::cos(roll * kRad), right, -std::sin(roll * kRad))};
}
Vec3 in_device(const Attitude& a, const Vec3& w) {
    const auto d = [&w](const Vec3& v) { return v.x * w.x + v.y * w.y + v.z * w.z; };
    return {d(a.right), d(a.top), d(a.out)};
}

// Central Europe: 49.5 µT, dip 66°.
const Vec3 kField{0.0, 49.5 * std::cos(66 * kRad), -49.5 * std::sin(66 * kRad)};
const Vec3 kGravity{0.0, 0.0, 9.81};

void test_heading() {
    for (double heading = 0; heading < 360; heading += 15) {
        for (const double pitch : {0.0, 30.0, 60.0, -45.0}) {
            for (const double roll : {0.0, 25.0, -40.0, 180.0}) {
                const auto a = attitude(heading, pitch, roll);
                const auto accel = in_device(a, kGravity);
                const auto field = in_device(a, kField);
                CHECK(angle_between(magnetic_heading_deg(accel, field), heading) < 1e-6);
                CHECK(std::fabs(magnetic_inclination_deg(accel, field) - 66.0) < 1e-6);
            }
        }
    }
    const auto upright = attitude(40, 88, 0);
    CHECK(std::isnan(magnetic_heading_deg(in_device(upright, kGravity), in_device(upright, kField))));
    CHECK(std::isnan(magnetic_heading_deg({0, 0, 0}, {1, 2, 3})));
    CHECK(std::isnan(magnetic_heading_deg({0, 0, 9.8}, {0, 0, 0})));
    CHECK(std::isnan(magnetic_heading_deg({0, 0, 9.8}, {0, 0, -40})));  // no horizontal field
}

// A magnetised, distorting device: offset larger than the Earth's field.
Vec3 distorted(const Vec3& f) {
    return {1.12 * f.x + 0.05 * f.y - 0.03 * f.z + 62.0, 0.05 * f.x + 0.93 * f.y + 0.04 * f.z - 35.0,
            -0.03 * f.x + 0.04 * f.y + 1.02 * f.z + 18.0};
}

void turn_around(MagneticCalibrator& calibrator, std::mt19937& random, double noise_ut, int readings) {
    std::normal_distribution<double> noise(0.0, noise_ut);
    for (int i = 0; i < readings; ++i) {
        const auto raw = distorted(in_device(attitude(i * 11.0, 80.0 * std::sin(i * 0.043), i * 3.7), kField));
        calibrator.add({raw.x + noise(random), raw.y + noise(random), raw.z + noise(random)});
    }
}

void test_calibration() {
    std::mt19937 random(1);
    MagneticCalibrator calibrator;
    MagneticCalibration calibration;
    CHECK(calibrator.fit(calibration) == MagneticCalibrator::Result::NeedsMoreSamples && !calibration.valid);
    turn_around(calibrator, random, 0.6, 500);
    CHECK(calibrator.coverage() > 0.9);
    CHECK(calibrator.fit(calibration) == MagneticCalibrator::Result::Ok);
    CHECK(calibration.valid && calibrator.residual() < 0.03);
    double worst = 0.0;
    double worst_raw = 0.0;
    for (double heading = 0; heading < 360; heading += 10) {
        const auto a = attitude(heading, 25, 10);
        const auto raw = distorted(in_device(a, kField));
        const auto accel = in_device(a, kGravity);
        worst = std::max(worst, angle_between(magnetic_heading_deg(accel, calibration.apply(raw)), heading));
        worst_raw = std::max(worst_raw, angle_between(magnetic_heading_deg(accel, raw), heading));
        const auto f = calibration.apply(raw);
        CHECK(std::fabs(std::sqrt(f.x * f.x + f.y * f.y + f.z * f.z) / 49.5 - 1.0) < 0.06);
    }
    std::printf("heading error: %.1f deg uncalibrated, %.1f deg calibrated\n", worst_raw, worst);
    CHECK(worst < 2.0 && worst_raw > 30.0);
}

void test_calibration_refused() {
    MagneticCalibration calibration;
    // Turned flat on a table only.
    MagneticCalibrator flat;
    for (int i = 0; i < 400; ++i) {
        flat.add(distorted(in_device(attitude(i * 7.0, 2.0 * std::sin(i * 0.1), 0), kField)));
    }
    CHECK(flat.fit(calibration) == MagneticCalibrator::Result::NeedsMoreDirections);
    // A magnet that comes closer during the calibration.
    std::mt19937 random(2);
    MagneticCalibrator disturbed;
    std::uniform_real_distribution<double> magnet(-40.0, 40.0);
    for (int i = 0; i < 500; ++i) {
        const auto f = in_device(attitude(i * 11.0, 80.0 * std::sin(i * 0.043), i * 3.7), kField);
        disturbed.add({f.x + magnet(random), f.y, f.z + magnet(random)});
    }
    CHECK(disturbed.fit(calibration) != MagneticCalibrator::Result::Ok);
    CHECK(!calibration.valid);
    // Not moving: one reading is kept.
    MagneticCalibrator still;
    for (int i = 0; i < 100; ++i) still.add({20, 0, -40});
    CHECK(still.samples() == 1);
    CHECK(!still.add({NAN, 0, 0}));
}

void test_calibration_text() {
    MagneticCalibration c;
    c.valid = true;
    c.offset = {12.5, -40.25, 3.0};
    c.xx = 1.1;
    c.yy = 0.95;
    c.zz = 0.97;
    c.xy = 0.02;
    c.xz = -0.03;
    c.yz = 0.01;
    const std::string text = calibration_to_text(c);
    const auto back = calibration_from_text("# comment\n" + text);
    CHECK(back.valid);
    const Vec3 a = c.apply({30.0, 5.0, -20.0});
    const Vec3 b = back.apply({30.0, 5.0, -20.0});
    CHECK(std::fabs(a.x - b.x) < 1e-3 && std::fabs(a.y - b.y) < 1e-3 && std::fabs(a.z - b.z) < 1e-3);
    CHECK(!calibration_from_text("").valid);
    CHECK(!calibration_from_text(text.substr(0, text.find("yz="))).valid);  // cut off
    CHECK(!calibration_from_text(text + "xx=nan\n").valid);
    CHECK(!calibration_from_text(text + "xx=abc\n").valid);
    CHECK(!calibration_from_text(text + "xx=-1\n").valid);
    CHECK(!calibration_from_text(text + "xx=50\n").valid);
}

void test_filter() {
    CompassFilter f;
    CHECK(!f.started());
    f.add({0, 0, 9.8}, {0, 20, -44}, 0.05);
    CHECK(f.started());
    CHECK(std::fabs(f.magnetic().y - 20.0) < 1e-9);  // the first reading counts fully
    // Across north: 350° then 10° pass through 0, not through 180.
    const auto level = [](double heading) {
        const double a = heading * 3.14159265358979 / 180.0;
        return Vec3{-20.0 * std::sin(a), 20.0 * std::cos(a), -44.0};
    };
    f.reset();
    f.add({0, 0, 9.8}, level(350), 0.05);
    for (int i = 0; i < 100; ++i) {
        f.add({0, 0, 9.8}, level(10), 0.05);
        const double h = magnetic_heading_deg(f.accel(), f.magnetic());
        CHECK(h > 349.0 || h < 11.0);
    }
    CHECK(angle_between(magnetic_heading_deg(f.accel(), f.magnetic()), 10.0) < 0.1);
    CHECK(std::fabs(tilt_deg({0, 0, 9.8})) < 1e-6);
    CHECK(std::fabs(tilt_deg({0, 9.8, 0}) - 90.0) < 1e-6);
    CHECK(std::isnan(tilt_deg({0, 0, 0})));
}

}  // namespace

int main() {
    test_wmm();
    test_heading();
    test_calibration();
    test_calibration_refused();
    test_calibration_text();
    test_filter();
    std::printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
