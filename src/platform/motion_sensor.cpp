/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "motion_sensor.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <utility>

namespace platform {
namespace {

constexpr double kGaussToMicrotesla = 100.0;
constexpr size_t kMaxQueued = 100;  // 5 s, if nobody takes them

bool read_number(const std::string& path, double& value) {
    std::ifstream file(path);
    return static_cast<bool>(file >> value) && std::isfinite(value);
}

// <prefix>_x_raw and so on, times <prefix>_scale (common) or <prefix>_x_scale.
bool read_vector(const std::string& prefix, model::Vec3& out) {
    double common = 0.0;
    const bool has_common = read_number(prefix + "_scale", common);
    const auto axis = [&](const char* name, double& value) {
        double raw = 0.0;
        double scale = common;
        if (!read_number(prefix + name + "_raw", raw) || (!has_common && !read_number(prefix + name + "_scale", scale))) {
            return false;
        }
        value = raw * scale;
        return true;
    };
    return axis("_x", out.x) && axis("_y", out.y) && axis("_z", out.z);
}

}  // namespace

MotionSensor::MotionSensor(std::string iio_root) {
    std::error_code error;
    for (std::filesystem::directory_iterator it(iio_root, error), end; !error && it != end; it.increment(error)) {
        const std::string path = it->path().string();
        std::ifstream file(path + "/name");
        std::string name;
        std::getline(file, name);
        std::error_code ignored;
        if (name.find("bmi270") != std::string::npos && std::filesystem::exists(path + "/in_accel_x_raw", ignored)) {
            accel_path_ = path;
            accel_name_ = name;
        }
        else if (name.find("bmm150") != std::string::npos && std::filesystem::exists(path + "/in_magn_x_raw", ignored)) {
            magnetic_path_ = path;
            magnetic_name_ = name;
        }
    }
}

MotionSensor::~MotionSensor() {
    stop();
}

std::string MotionSensor::description() const {
    return "accelerometer " + (accel_name_.empty() ? std::string("not found") : accel_name_) + ", magnetometer " +
           (magnetic_name_.empty() ? std::string("not found") : magnetic_name_);
}

bool MotionSensor::read(MotionSample& sample) const {
    model::Vec3 accel;
    model::Vec3 magnetic;
    if (!available() || !read_vector(accel_path_ + "/in_accel", accel) ||
        !read_vector(magnetic_path_ + "/in_magn", magnetic)) {
        return false;
    }
    // Mounting in the CardputerZero, as in M5Stack's Compass app.
    sample.accel = {accel.y, -accel.x, accel.z};
    sample.magnetic = {magnetic.y * kGaussToMicrotesla, magnetic.x * kGaussToMicrotesla,
                       -magnetic.z * kGaussToMicrotesla};
    return true;
}

void MotionSensor::start() {
    if (running() || !available()) {
        return;
    }
    stop_ = false;
    failed_ = false;
    samples_.clear();
    thread_ = std::thread([this] { run(); });
}

void MotionSensor::stop() {
    if (!running()) {
        return;
    }
    {
        const std::lock_guard<std::mutex> lock(mutex_);
        stop_ = true;
    }
    wake_.notify_all();
    thread_.join();
}

void MotionSensor::run() {
    auto next = std::chrono::steady_clock::now();
    std::unique_lock<std::mutex> lock(mutex_);
    while (!stop_) {
        lock.unlock();
        MotionSample sample;
        const bool ok = read(sample);
        lock.lock();
        failed_ = !ok;
        if (ok && samples_.size() < kMaxQueued) {
            samples_.push_back(sample);
        }
        // A slow read must not be followed by a burst.
        next = std::max(next + std::chrono::milliseconds(kSampleIntervalMs), std::chrono::steady_clock::now());
        wake_.wait_until(lock, next, [this] { return stop_; });
    }
}

bool MotionSensor::take(std::vector<MotionSample>& out) {
    out.clear();
    const std::lock_guard<std::mutex> lock(mutex_);
    std::swap(out, samples_);
    return !failed_;
}

}  // namespace platform
