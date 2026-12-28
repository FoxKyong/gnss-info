// SPDX-License-Identifier: GPL-3.0-or-later
// Serial source against a fake receiver on a pseudo terminal: port lookup,
// automatic baud rate, connector switches, unplugging.

#include "gnss_source.h"
#include "receiver_config.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include <fcntl.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <unistd.h>

namespace fs = std::filesystem;
using namespace platform;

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

const std::string kSentence = "$GNRMC,130000.00,V,,,,,,,101226,,,N,V*1D";

speed_t speed_of(int baud) {
    switch (baud) {
        case 9600: return B9600;
        case 38400: return B38400;
        case 115200: return B115200;
        case 57600: return B57600;
    }
    return B0;
}

// Sends one sentence every 100 ms; noise while the port is set to another rate.
class FakeReceiver {
public:
    explicit FakeReceiver(int baud) : speed_(speed_of(baud)) {
        master_ = posix_openpt(O_RDWR | O_NOCTTY | O_CLOEXEC);
        grantpt(master_);
        unlockpt(master_);
        path_ = ptsname(master_);
        keep_open_ = ::open(path_.c_str(), O_RDWR | O_NOCTTY | O_CLOEXEC);  // no hangup between opens
        termios tio{};
        tcgetattr(keep_open_, &tio);
        cfmakeraw(&tio);
        tcsetattr(keep_open_, TCSANOW, &tio);
        thread_ = std::thread([this] {
            while (running_) {
                termios now{};
                tcgetattr(master_, &now);
                const std::string data = cfgetospeed(&now) == speed_ ? kSentence + "\r\n" : "\xf8\x80\x06\n\xe0$x\xfe";
                if (!silent_ && ::write(master_, data.data(), data.size()) < 0) {
                    break;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
            }
        });
    }
    ~FakeReceiver() { unplug(); }
    void unplug() {
        running_ = false;
        if (thread_.joinable()) {
            thread_.join();
            ::close(keep_open_);
            ::close(master_);
        }
    }
    const std::string& path() const { return path_; }
    void set_rate(int baud) { speed_ = speed_of(baud); }
    void set_silent(bool silent) { silent_ = silent; }

private:
    std::atomic<speed_t> speed_;
    std::atomic<bool> running_{true};
    std::atomic<bool> silent_{false};
    int master_{-1};
    int keep_open_{-1};
    std::string path_;
    std::thread thread_;
};

bool wait_for(const std::function<bool()>& condition, int ms) {
    for (int waited = 0; waited < ms; waited += 20) {
        if (condition()) {
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    return condition();
}

fs::path dir;

std::string file(const char* name, const std::string& text) {
    const auto path = (dir / name).string();
    std::ofstream(path) << text;
    return path;
}

std::string read(const std::string& path) {
    std::ifstream in(path);
    std::string text;
    std::getline(in, text);
    return text;
}

void test_config() {
    const auto cap = make_source_config("cap", 0);
    CHECK(cap.kind == ReceiverKind::Cap && cap.device == "/dev/ttyS0" && cap.baud == 115200);
    CHECK(cap.power_path == "/sys/class/leds/ext_5v_out/brightness" && cap.uart_select_path.empty());
    CHECK(make_source_config("cap", 9600).baud == 9600);
    const auto grove = make_source_config("grove", 0);
    CHECK(grove.kind == ReceiverKind::Grove && grove.device == "/dev/ttyS0" && grove.baud == 0);
    CHECK(grove.power_path == "/sys/class/leds/grove_5v_out/brightness");
    CHECK(grove.uart_select_path == "/sys/class/leds/grove_fun/brightness");
    CHECK(grove.other_power_path == cap.power_path);
    const auto usb = make_source_config("usb", 38400);
    CHECK(usb.kind == ReceiverKind::Usb && usb.device.empty() && usb.power_path.empty() && usb.baud == 38400);
    const auto path = make_source_config("/dev/ttyAMA0", 0);
    CHECK(path.kind == ReceiverKind::Path && path.device == "/dev/ttyAMA0" && path.power_path.empty());
    CHECK(is_valid_receiver("cap") && is_valid_receiver("/dev/ttyUSB1"));
    CHECK(!is_valid_receiver("") && !is_valid_receiver("/") && !is_valid_receiver("ttyUSB1"));
    CHECK(is_supported_baud(115200) && !is_supported_baud(0) && !is_supported_baud(12345));
}

void test_usb_ports() {
    const auto dev = dir / "dev";
    fs::create_directories(dev);
    for (const char* name : {"ttyUSB10", "ttyUSB2", "ttyACM1", "ttyS0", "ttyUSB", "ttyACMx", "ttyACM0"}) {
        std::ofstream(dev / name) << "";
    }
    const auto ports = usb_serial_ports(dev.string());
    CHECK(ports.size() == 4);
    if (ports.size() == 4) {
        CHECK(ports[0] == (dev / "ttyACM0").string());
        CHECK(ports[1] == (dev / "ttyACM1").string());
        CHECK(ports[2] == (dev / "ttyUSB2").string());
        CHECK(ports[3] == (dev / "ttyUSB10").string());
    }
    CHECK(usb_serial_ports((dir / "none").string()).empty());
}

void test_checksum() {
    CHECK(has_valid_nmea_checksum(kSentence));
    CHECK(!has_valid_nmea_checksum("$GNRMC,130000.00,V,,,,,,,101226,,,N,V*1E"));
    CHECK(!has_valid_nmea_checksum("$GNRMC,130000.00,V"));
    CHECK(!has_valid_nmea_checksum(""));
    CHECK(!has_valid_nmea_checksum("$*00"));
}

void test_auto_baud() {
    FakeReceiver receiver(38400);  // the second rate tried
    auto config = make_source_config(receiver.path(), 0);
    GnssSource source(config);
    CHECK(source.status().baud_searching);
    CHECK(source.status().description == receiver.path() + " @ auto");
    source.start();
    CHECK(wait_for([&] { return source.status().last_valid_ms != 0; }, 8000));
    auto status = source.status();
    CHECK(status.baud == 38400 && !status.baud_searching);
    CHECK(status.description == receiver.path() + " @ 38400");
    std::vector<ReceivedLine> lines;
    source.drain(lines);
    CHECK(!lines.empty());
    size_t valid = 0;
    for (const auto& line : lines) {
        valid += line.text == kSentence;
    }
    CHECK(valid + 1 >= lines.size());  // noise of the wrong rate is not passed on

    // A long pause alone does not start a new search.
    receiver.set_silent(true);
    std::this_thread::sleep_for(std::chrono::milliseconds(3500));
    receiver.set_silent(false);
    std::this_thread::sleep_for(std::chrono::milliseconds(500));
    CHECK(source.status().baud == 38400 && !source.status().baud_searching);

    // The receiver changes its rate: found again (next rate in the order).
    receiver.set_rate(115200);
    CHECK(wait_for([&] { return source.status().baud == 115200 && !source.status().baud_searching; }, 12000));
    source.stop();
}

// The rate that worked last time is tried first; a wrong one costs one trial.
void test_first_baud() {
    FakeReceiver receiver(57600);  // the fourth rate in the usual order
    auto config = make_source_config(receiver.path(), 0);
    config.first_baud = 57600;
    {
        GnssSource source(config);
        source.start();
        CHECK(wait_for([&] { return source.status().last_valid_ms != 0; }, 1500));
        CHECK(source.status().baud == 57600 && !source.status().baud_searching);
        source.stop();
    }
    receiver.set_rate(9600);
    GnssSource source(config);
    source.start();
    CHECK(wait_for([&] { return source.status().last_valid_ms != 0; }, 4500));
    CHECK(source.status().baud == 9600);
    source.stop();
}

void test_fixed_baud_keeps_noise() {
    FakeReceiver receiver(9600);
    GnssSource source(make_source_config(receiver.path(), 57600));
    source.start();
    std::this_thread::sleep_for(std::chrono::milliseconds(3000));
    const auto status = source.status();
    CHECK(status.baud == 57600 && !status.baud_searching);
    CHECK(status.open && status.bytes > 0 && status.last_valid_ms == 0);
    CHECK(status.unreadable_since_ms != 0);
    std::vector<ReceivedLine> lines;
    CHECK(source.drain(lines) > 0);  // visible on the NMEA page
    source.stop();
}

void test_usb_plug_and_unplug() {
    const auto dev = dir / "usbdev";
    fs::create_directories(dev);
    auto config = make_source_config("usb", 9600);
    config.dev_dir = dev.string();
    GnssSource source(config);
    CHECK(source.status().description == "USB @ 9600");
    source.start();
    CHECK(wait_for([&] { return source.status().error == "no USB serial port found"; }, 1000));
    CHECK(!source.status().open);

    auto first = std::make_unique<FakeReceiver>(9600);
    fs::create_symlink(first->path(), dev / "ttyUSB0");
    CHECK(wait_for([&] { return source.status().last_valid_ms != 0; }, 4000));
    CHECK(source.status().open && source.status().error.empty());
    CHECK(source.status().device == (dev / "ttyUSB0").string());

    fs::remove(dev / "ttyUSB0");
    first->unplug();
    CHECK(wait_for([&] { return !source.status().open; }, 3000));

    // Back under another name.
    FakeReceiver second(9600);
    fs::create_symlink(second.path(), dev / "ttyUSB1");
    CHECK(wait_for([&] { return source.status().open && source.status().device == (dev / "ttyUSB1").string(); }, 5000));
    source.stop();
}

void test_grove_switches() {
    FakeReceiver receiver(9600);
    auto config = make_source_config("grove", 9600);
    config.device = receiver.path();
    config.power_path = file("grove_5v", "0\n");
    config.uart_select_path = file("grove_fun", "255\n");
    config.other_power_path = file("ext_5v", "0\n");
    {
        GnssSource source(config);
        source.start();
        CHECK(read(config.power_path) == "1");
        CHECK(read(config.uart_select_path) == "0");
        CHECK(read(config.other_power_path) == "0");
        CHECK(source.status().power_state == PowerState::SwitchedOn && !source.status().other_powered);
        source.stop();
    }
    CHECK(read(config.power_path) == "0");
    CHECK(read(config.uart_select_path) == "255");

    // Already set up by someone else: nothing is changed, before or after.
    file("grove_5v", "1\n");
    file("grove_fun", "0\n");
    file("ext_5v", "255\n");
    {
        GnssSource source(config);
        source.start();
        CHECK(source.status().power_state == PowerState::AlreadyOn);
        CHECK(source.status().other_powered);
    }
    CHECK(read(config.power_path) == "1");
    CHECK(read(config.uart_select_path) == "0");
    CHECK(read(config.other_power_path) == "255");
}

// Other apps: one keeps the port for itself, one cuts the power after we started.
void test_other_apps() {
    FakeReceiver receiver(115200);
    auto config = make_source_config("cap", 115200);
    config.device = receiver.path();
    config.power_path = file("cap_5v", "1\n");
    config.other_power_path.clear();
    const int other = ::open(receiver.path().c_str(), O_RDWR | O_NOCTTY);
    CHECK(other >= 0 && ::ioctl(other, TIOCEXCL) == 0);
    GnssSource source(config);
    source.start();
    if (::geteuid() != 0) {  // root may open it anyway
        CHECK(wait_for([&] { return source.status().port_busy; }, 1500));
        CHECK(!source.status().open);
    }
    CHECK(::ioctl(other, TIOCNXCL) == 0);
    CHECK(wait_for([&] { return source.status().open && !source.status().port_busy; }, 4000));
    ::close(other);

    // While data comes the switch is not looked at.
    CHECK(source.status().power_state == PowerState::AlreadyOn);
    receiver.unplug();
    source.stop();
    CHECK(read(config.power_path) == "1");  // was on before us

    FakeReceiver silent(115200);
    config.device = silent.path();
    file("cap_5v", "1\n");
    GnssSource second(config);
    silent.set_silent(true);
    second.start();
    CHECK(wait_for([&] { return second.status().open; }, 1500));
    file("cap_5v", "0\n");
    CHECK(wait_for([&] { return second.status().power_lost == 1; }, 7000));
    CHECK(read(config.power_path) == "1");
    CHECK(second.status().power_switched_on);
    second.stop();
    CHECK(read(config.power_path) == "0");  // ours now, so off on exit
}

}  // namespace

// Without an argument everything runs; ctest runs the slow parts in parallel.
int main(int argc, char** argv) {
    const std::string part = argc > 1 ? argv[1] : "all";
    const auto wanted = [&part](const char* name) { return part == "all" || part == name; };
    dir = fs::temp_directory_path() / ("gnss-info-source-test-" + std::to_string(::getpid()));
    fs::create_directories(dir);
    if (wanted("basics")) {
        test_config();
        test_usb_ports();
        test_checksum();
        test_grove_switches();
    }
    if (wanted("fixed_baud")) test_fixed_baud_keeps_noise();
    if (wanted("other_apps")) test_other_apps();
    if (wanted("usb")) test_usb_plug_and_unplug();
    if (wanted("auto_baud")) test_auto_baud();
    if (wanted("first_baud")) test_first_baud();
    fs::remove_all(dir);
    std::printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 && checks > 0 ? 0 : 1;
}
