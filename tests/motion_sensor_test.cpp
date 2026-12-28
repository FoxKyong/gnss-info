// SPDX-License-Identifier: GPL-3.0-or-later
// Finding and reading the IIO sensors in a directory made like the kernel's.

#include "motion_sensor.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>

namespace fs = std::filesystem;
using platform::MotionSample;
using platform::MotionSensor;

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

void put(const fs::path& path, const std::string& text) {
    fs::create_directories(path.parent_path());
    std::ofstream(path) << text << "\n";
}

bool near(double a, double b) { return std::fabs(a - b) < 1e-6; }

}  // namespace

int main() {
    char pattern[] = "/tmp/gnss-info-iio-XXXXXX";
    const char* made = mkdtemp(pattern);
    if (!made) {
        return 1;
    }
    const fs::path root = made;

    CHECK(!MotionSensor((root / "missing").string()).available());
    CHECK(!MotionSensor(root.string()).available());

    // A CardputerZero without the magnetometer, and an unrelated sensor.
    const fs::path imu = root / "iio:device0";
    put(imu / "name", "bmi270");
    put(imu / "in_accel_x_raw", "100");
    put(imu / "in_accel_y_raw", "-200");
    put(imu / "in_accel_z_raw", "4000");
    put(imu / "in_accel_scale", "0.0025");
    put(root / "iio:device1" / "name", "adc");
    {
        MotionSensor sensor(root.string());
        CHECK(!sensor.available());
        CHECK(sensor.description() == "accelerometer bmi270, magnetometer not found");
        MotionSample sample;
        CHECK(!sensor.read(sample));
        sensor.start();
        CHECK(!sensor.running());
    }

    const fs::path mag = root / "iio:device2";
    put(mag / "name", "bmm150_magn");
    put(mag / "in_magn_x_raw", "20");
    put(mag / "in_magn_y_raw", "-30");
    put(mag / "in_magn_z_raw", "45");
    put(mag / "in_magn_scale", "0.01");
    MotionSensor sensor(root.string());
    CHECK(sensor.available());
    MotionSample s;
    CHECK(sensor.read(s));
    CHECK(near(s.accel.x, -0.5) && near(s.accel.y, -0.25) && near(s.accel.z, 10.0));
    CHECK(near(s.magnetic.x, -30.0) && near(s.magnetic.y, 20.0) && near(s.magnetic.z, -45.0));

    // One scale per axis.
    fs::remove(mag / "in_magn_scale");
    CHECK(!sensor.read(s));
    put(mag / "in_magn_x_scale", "0.01");
    put(mag / "in_magn_y_scale", "0.01");
    put(mag / "in_magn_z_scale", "0.02");
    CHECK(sensor.read(s) && near(s.magnetic.z, -90.0));

    std::vector<MotionSample> samples;
    sensor.start();
    CHECK(sensor.running());
    std::this_thread::sleep_for(std::chrono::milliseconds(500));
    CHECK(sensor.take(samples));
    CHECK(samples.size() >= 3 && samples.size() <= 12);  // 50 ms apart; loose for a busy computer
    fs::remove(mag / "in_magn_x_raw");
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    CHECK(!sensor.take(samples));  // gone, e.g. the driver was unloaded
    put(mag / "in_magn_x_raw", "20");
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    CHECK(sensor.take(samples) && !samples.empty());
    sensor.stop();
    CHECK(!sensor.running());
    sensor.start();  // again
    CHECK(sensor.running());

    std::printf("%d checks, %d failures\n", checks, failures);
    sensor.stop();
    fs::remove_all(root);
    return failures == 0 ? 0 : 1;
}
