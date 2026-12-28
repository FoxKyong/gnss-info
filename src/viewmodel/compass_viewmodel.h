/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Compass heading for the Compass page: reads the sensors while the page is
 * open, applies the calibration, turns magnetic into true north with the
 * World Magnetic Model at the GNSS position, and runs the calibration.
 */

#pragma once

#include "compass.h"
#include "geomagnetic.h"
#include "gnss_state.h"
#include "motion_sensor.h"

#include <cstdint>
#include <string>
#include <vector>

namespace viewmodel {

class CompassViewModel {
public:
    CompassViewModel(std::string iio_root, std::string calibration_path);

    bool available() const { return sensor_.available(); }

    // Sensors run only in between. close() also cancels a running calibration.
    void open();
    void close();
    // Take the new readings; call a few times per second while open.
    void poll(const model::GnssState& gnss, uint64_t now_ms);

    bool reading() const { return filter_.started() && !failed_; }
    bool failed() const { return failed_; }

    double magnetic_heading_deg() const;  // NaN: no reading, or the top edge points up or down
    double true_heading_deg() const;      // NaN also until the first fix with a date
    bool field_known() const { return field_known_; }
    // From the World Magnetic Model; valid when field_known().
    const model::MagneticField& expected_field() const { return field_; }
    double strength_ut() const;
    double tilt_deg() const;

    bool calibrated() const { return calibration_.valid; }
    // The measured field is not the Earth's: iron or a magnet nearby, or an
    // outdated calibration (another module attached).
    bool disturbed() const;

    // Calibration: the user turns the device in all directions; it finishes
    // by itself. A failed or cancelled one keeps the calibration used before.
    void start_calibration(uint64_t now_ms);
    void cancel_calibration();
    bool calibrating() const { return calibrating_; }
    double calibration_progress() const { return progress_; }  // 0..1
    enum class CalibrationResult { None, Saved, NotSaved, Disturbed, TimedOut };
    CalibrationResult last_result() const { return last_result_; }
    uint64_t last_result_ms() const { return last_result_ms_; }

    static constexpr uint64_t kCalibrationTimeoutMs = 120000;
    static constexpr double kWantedCoverage = 0.88;  // 23 of 26 directions

private:
    void load();
    bool save() const;
    void finish(CalibrationResult result, uint64_t now_ms);
    void calibrate(uint64_t now_ms);

    platform::MotionSensor sensor_;
    std::string path_;
    model::MagneticCalibration calibration_;
    model::MagneticCalibrator calibrator_;
    model::CompassFilter filter_;
    std::vector<platform::MotionSample> samples_;
    model::MagneticField field_{};
    bool field_known_{false};
    uint64_t field_ms_{0};
    bool failed_{false};
    bool calibrating_{false};
    uint64_t calibration_start_ms_{0};
    size_t fitted_samples_{0};
    double progress_{0.0};
    CalibrationResult last_result_{CalibrationResult::None};
    uint64_t last_result_ms_{0};
};

}  // namespace viewmodel
