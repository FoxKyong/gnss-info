/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "compass_viewmodel.h"

#include "logger.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <limits>
#include <sstream>
#include <utility>

namespace viewmodel {
namespace {

constexpr double kNan = std::numeric_limits<double>::quiet_NaN();
constexpr uint64_t kFieldIntervalMs = 60000;
constexpr size_t kFitEvery = 10;  // new readings between two fits
// Allowed deviation from the model; ordinary surroundings differ by a few percent.
constexpr double kMaxStrengthError = 0.25;
constexpr double kMaxInclinationErrorDeg = 15.0;

}  // namespace

CompassViewModel::CompassViewModel(std::string iio_root, std::string calibration_path)
    : sensor_(std::move(iio_root)), path_(std::move(calibration_path)) {
    LOG_INFO("compass: {}", sensor_.description());
    if (available()) {
        load();
    }
}

void CompassViewModel::load() {
    std::ifstream file(path_);
    if (!file) {
        LOG_INFO("compass: not calibrated yet");
        return;
    }
    std::ostringstream text;
    text << file.rdbuf();
    calibration_ = model::calibration_from_text(text.str());
    if (calibration_.valid) {
        LOG_INFO("compass: calibration read from {}", path_);
    }
    else {
        LOG_WARN("compass: no usable calibration in {}", path_);
    }
}

bool CompassViewModel::save() const {
    const std::filesystem::path path(path_);
    std::error_code error;
    std::filesystem::create_directories(path.parent_path(), error);
    const std::string temporary = path_ + ".tmp";
    {
        std::ofstream file(temporary, std::ios::trunc);
        file << "# Magnetometer calibration of GNSS Info; delete to start over.\n"
             << model::calibration_to_text(calibration_);
        file.close();
        if (!file) {
            LOG_WARN("compass: cannot write {}", temporary);
            return false;
        }
    }
    std::filesystem::rename(temporary, path, error);
    if (error) {
        LOG_WARN("compass: cannot write {}: {}", path_, error.message());
        return false;
    }
    return true;
}

void CompassViewModel::open() {
    filter_.reset();
    failed_ = false;
    last_result_ = CalibrationResult::None;
    sensor_.start();
}

void CompassViewModel::close() {
    cancel_calibration();
    sensor_.stop();
}

void CompassViewModel::poll(const model::GnssState& gnss, uint64_t now_ms) {
    if (gnss.has_fix() && gnss.date_valid && (!field_known_ || now_ms - field_ms_ >= kFieldIntervalMs)) {
        const double altitude = std::isnan(gnss.altitude_msl) ? 0.0 : gnss.altitude_msl;
        field_ = model::magnetic_field(gnss.latitude, gnss.longitude, altitude,
                                       model::decimal_year(gnss.year, gnss.month, gnss.day));
        field_known_ = true;
        field_ms_ = now_ms;
    }

    const bool ok = sensor_.take(samples_);
    if (ok == failed_) {
        failed_ = !ok;
        if (failed_) {
            LOG_WARN("compass: the sensors cannot be read");
        }
    }
    for (const auto& sample : samples_) {
        if (calibrating_) {
            calibrator_.add(sample.magnetic);
        }
        filter_.add(sample.accel, calibration_.apply(sample.magnetic), platform::MotionSensor::kSampleIntervalMs / 1000.0);
    }
    if (calibrating_) {
        calibrate(now_ms);
    }
}

void CompassViewModel::calibrate(uint64_t now_ms) {
    const double directions = std::min(calibrator_.coverage() / kWantedCoverage, 1.0);
    const double readings =
        std::min(static_cast<double>(calibrator_.samples()) / model::MagneticCalibrator::kMinSamples, 1.0);
    progress_ = std::max(progress_, std::min(directions, readings));
    const bool full = calibrator_.samples() >= model::MagneticCalibrator::kMaxSamples;
    const bool enough = directions >= 1.0 && readings >= 1.0;
    if ((enough || full) && calibrator_.samples() >= fitted_samples_ + kFitEvery) {
        fitted_samples_ = calibrator_.samples();
        model::MagneticCalibration fitted;
        const auto result = calibrator_.fit(fitted);
        if (result == model::MagneticCalibrator::Result::Ok) {
            calibration_ = fitted;
            filter_.reset();
            LOG_INFO("compass: calibrated from {} readings, deviation {:.1f} %, offset {:.0f} {:.0f} {:.0f} uT",
                     calibrator_.samples(), calibrator_.residual() * 100.0, fitted.offset.x, fitted.offset.y,
                     fitted.offset.z);
            finish(save() ? CalibrationResult::Saved : CalibrationResult::NotSaved, now_ms);
            return;
        }
        if (full) {
            LOG_WARN("compass: calibration failed, deviation {:.1f} %", calibrator_.residual() * 100.0);
            finish(CalibrationResult::Disturbed, now_ms);
            return;
        }
    }
    if (now_ms - calibration_start_ms_ >= kCalibrationTimeoutMs || full) {
        LOG_WARN("compass: calibration ended without a result, {} readings, {:.0f} % of the directions",
                 calibrator_.samples(), calibrator_.coverage() * 100.0);
        finish(enough ? CalibrationResult::Disturbed : CalibrationResult::TimedOut, now_ms);
    }
}

void CompassViewModel::start_calibration(uint64_t now_ms) {
    calibrator_.reset();
    calibrating_ = true;
    calibration_start_ms_ = now_ms;
    fitted_samples_ = 0;
    progress_ = 0.0;
    last_result_ = CalibrationResult::None;
}

void CompassViewModel::cancel_calibration() {
    calibrating_ = false;
    calibrator_.reset();
}

void CompassViewModel::finish(CalibrationResult result, uint64_t now_ms) {
    cancel_calibration();
    last_result_ = result;
    last_result_ms_ = now_ms;
}

double CompassViewModel::magnetic_heading_deg() const {
    return reading() ? model::magnetic_heading_deg(filter_.accel(), filter_.magnetic()) : kNan;
}

double CompassViewModel::true_heading_deg() const {
    const double magnetic = magnetic_heading_deg();
    if (!field_known_ || std::isnan(magnetic)) {
        return kNan;
    }
    const double heading = std::fmod(magnetic + field_.declination_deg + 360.0, 360.0);
    return heading;
}

double CompassViewModel::strength_ut() const {
    return reading() ? model::strength(filter_.magnetic()) : kNan;
}

double CompassViewModel::tilt_deg() const {
    return reading() ? model::tilt_deg(filter_.accel()) : kNan;
}

bool CompassViewModel::disturbed() const {
    if (!reading() || !calibration_.valid) {
        return false;
    }
    const double measured = strength_ut();
    if (!field_known_) {
        return measured < model::MagneticCalibrator::kMinStrengthUt || measured > model::MagneticCalibrator::kMaxStrengthUt;
    }
    return std::fabs(measured / field_.strength_ut - 1.0) > kMaxStrengthError ||
           std::fabs(model::magnetic_inclination_deg(filter_.accel(), filter_.magnetic()) - field_.inclination_deg) >
               kMaxInclinationErrorDeg;
}

}  // namespace viewmodel
