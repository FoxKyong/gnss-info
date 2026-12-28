/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Compass heading from an accelerometer and a magnetometer, and the
 * calibration of the magnetometer. Pure maths, no I/O.
 *
 * Vectors are in device coordinates: x to the right edge of the display,
 * y to its top edge, z out of the display. At rest the accelerometer
 * reads +g upwards. Magnetic field in microtesla.
 */

#pragma once

#include <cstddef>
#include <string>
#include <vector>

namespace model {

struct Vec3 {
    double x{0.0}, y{0.0}, z{0.0};
};

// Magnetic heading of the top edge, 0..360°, corrected for tilt; NaN when
// the top edge points almost straight up or down, or the input is unusable.
double magnetic_heading_deg(const Vec3& accel, const Vec3& magnetic);

// Angle of the field below the horizontal, for comparison with the model.
double magnetic_inclination_deg(const Vec3& accel, const Vec3& magnetic);

// corrected = matrix * (raw - offset). The offset is the field of magnetised
// parts that move with the device (battery, screws, an attached Cap), the
// symmetric matrix undoes the distortion by its soft iron.
struct MagneticCalibration {
    bool valid{false};
    Vec3 offset;
    double xx{1.0}, yy{1.0}, zz{1.0}, xy{0.0}, xz{0.0}, yz{0.0};

    Vec3 apply(const Vec3& raw) const;
};

// Text form for the calibration file; from_text gives an invalid calibration
// when a value is missing or implausible.
std::string calibration_to_text(const MagneticCalibration& calibration);
MagneticCalibration calibration_from_text(const std::string& text);

// Smooths the heading by averaging both vectors over about kTimeConstantS, so
// it neither jumps at north nor follows the noise of one reading.
class CompassFilter {
public:
    static constexpr double kTimeConstantS = 0.4;

    void reset() { started_ = false; }
    void add(const Vec3& accel, const Vec3& magnetic, double dt_s);
    bool started() const { return started_; }
    const Vec3& accel() const { return accel_; }
    const Vec3& magnetic() const { return magnetic_; }

private:
    bool started_{false};
    Vec3 accel_;
    Vec3 magnetic_;
};

double strength(const Vec3& v);
// Angle between the display and the horizontal, 0..180°; NaN without a reading.
double tilt_deg(const Vec3& accel);

// Collects readings while the device is turned in all directions and fits an
// ellipsoid to them.
class MagneticCalibrator {
public:
    static constexpr size_t kMaxSamples = 600;
    static constexpr size_t kMinSamples = 60;
    static constexpr double kMinStepUt = 3.0;       // readings closer to the last one add nothing
    static constexpr double kMaxResidual = 0.06;    // RMS deviation from the sphere, relative
    static constexpr double kMaxAxisRatio = 1.8;    // longest to shortest axis
    static constexpr double kMinStrengthUt = 15.0;  // Earth: 22 to 67
    static constexpr double kMaxStrengthUt = 90.0;

    enum class Result {
        Ok,
        NeedsMoreSamples,
        NeedsMoreDirections,
        Disturbed,  // no good ellipsoid: magnets or iron nearby, or the field changed
    };

    void reset() { samples_.clear(); }
    bool add(const Vec3& raw);  // true when kept
    size_t samples() const { return samples_.size(); }
    // Directions seen so far, 0..1 (of 26 directions around the middle of the readings).
    double coverage() const;
    Result fit(MagneticCalibration& calibration) const;
    // RMS deviation of the last successful or disturbed fit, relative; for the log.
    double residual() const { return residual_; }

private:
    std::vector<Vec3> samples_;
    mutable double residual_{0.0};
};

}  // namespace model
