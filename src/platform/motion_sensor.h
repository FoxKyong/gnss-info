/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Accelerometer (BMI270) and magnetometer (BMM150) of the CardputerZero,
 * read through the kernel's IIO files. Not every CardputerZero has the
 * magnetometer. Reads only between start() and stop(), on its own thread:
 * the kernel lets the sensors sleep when nobody asks.
 */

#pragma once

#include "compass.h"

#include <condition_variable>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace platform {

struct MotionSample {
    model::Vec3 accel;     // m/s², device coordinates (see compass.h)
    model::Vec3 magnetic;  // microtesla, device coordinates, not calibrated
};

class MotionSensor {
public:
    static constexpr const char* kIioRoot = "/sys/bus/iio/devices";
    static constexpr int kSampleIntervalMs = 50;

    explicit MotionSensor(std::string iio_root = kIioRoot);
    ~MotionSensor();

    MotionSensor(const MotionSensor&) = delete;
    MotionSensor& operator=(const MotionSensor&) = delete;

    // Both sensors found. Only the two known types: how they are mounted in
    // the device, and so the axes, is known for them alone.
    bool available() const { return !accel_path_.empty() && !magnetic_path_.empty(); }
    std::string description() const;  // what was found, for the log

    void start();
    void stop();
    bool running() const { return thread_.joinable(); }

    // Moves the samples taken since the last call to out. False when the last read failed.
    bool take(std::vector<MotionSample>& out);

    // One reading; false when a file cannot be read.
    bool read(MotionSample& sample) const;

private:
    void run();

    std::string accel_path_;
    std::string magnetic_path_;
    std::string accel_name_;
    std::string magnetic_name_;

    std::thread thread_;
    std::mutex mutex_;
    std::condition_variable wake_;
    bool stop_{false};
    bool failed_{false};
    std::vector<MotionSample> samples_;
};

}  // namespace platform
