/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "gnss_source.h"

#include "receiver_config.h"

#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <fstream>
#include <utility>

#include <fcntl.h>
#include <poll.h>
#include <termios.h>
#include <unistd.h>

namespace platform {
namespace {

constexpr size_t kMaxQueuedLines = 2000;
constexpr size_t kMaxLineLength = 200;  // NMEA allows 82; be lenient with proprietary lines

// Automatic baud rate: the common rates of GNSS modules first. A rate gets
// kRateTrialMs of incoming data (two epochs at 1 Hz) to show a valid sentence.
constexpr std::array<int, kBaudRates.size()> kAutoRates = {9600, 38400, 115200, 57600, 230400, 460800, 19200, 4800, 921600};
constexpr uint64_t kRateTrialMs = 2300;
constexpr uint64_t kRateLostMs = 6000;   // rate was right, then only noise: search again
constexpr uint64_t kSilenceMs = 3000;    // a pause this long restarts the measurement
constexpr uint64_t kPowerCheckMs = 2000;
constexpr int kMaxPowerLost = 5;         // then somebody means it

speed_t baud_constant(int baud) {
    switch (baud) {
        case 4800: return B4800;
        case 9600: return B9600;
        case 19200: return B19200;
        case 38400: return B38400;
        case 57600: return B57600;
        case 115200: return B115200;
        case 230400: return B230400;
        case 460800: return B460800;
        case 921600: return B921600;
        default: return B115200;
    }
}

bool read_file(const std::string& path, std::string& out) {
    std::ifstream in(path);
    if (!in) {
        return false;
    }
    std::getline(in, out);
    return true;
}

bool write_file(const std::string& path, const char* value) {
    std::ofstream out(path);
    if (!out) {
        return false;
    }
    out << value;
    return static_cast<bool>(out);
}

std::string errno_text(const std::string& what) {
    return what + ": " + std::strerror(errno);
}

bool is_rmc(const std::string& line) {
    return line.size() > 6 && line[0] == '$' && line.compare(3, 3, "RMC") == 0;
}

// Sleep in small steps so stop() stays responsive.
void sleep_while(const std::atomic<bool>& running, int ms) {
    const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
    while (running && std::chrono::steady_clock::now() < until) {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
}

}  // namespace

const char* receiver_kind_name(ReceiverKind kind) {
    switch (kind) {
        case ReceiverKind::Cap: return "Cap";
        case ReceiverKind::Grove: return "Grove";
        case ReceiverKind::Usb: return "USB";
        case ReceiverKind::Path: return "Port";
    }
    return "?";
}

bool has_valid_nmea_checksum(const std::string& line) {
    const auto hex = [](char c) {
        return c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
    };
    if (line.size() < 9 || line.front() != '$' || line[line.size() - 3] != '*') {
        return false;
    }
    unsigned char sum = 0;
    for (size_t i = 1; i < line.size() - 3; ++i) {
        sum = static_cast<unsigned char>(sum ^ static_cast<unsigned char>(line[i]));
    }
    const int high = hex(line[line.size() - 2]);
    const int low = hex(line[line.size() - 1]);
    return high >= 0 && low >= 0 && sum == static_cast<unsigned char>(high * 16 + low);
}

int64_t realtime_us() {
    using namespace std::chrono;
    return static_cast<int64_t>(
        duration_cast<microseconds>(system_clock::now().time_since_epoch()).count());
}

uint64_t monotonic_ms() {
    using namespace std::chrono;
    return static_cast<uint64_t>(
        duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
}

GnssSource::GnssSource(GnssSourceConfig config) : config_(std::move(config)), rate_order_(kAutoRates) {
    // The rate that worked last time goes first, the others keep their order.
    const auto first = std::find(rate_order_.begin(), rate_order_.end(), config_.first_baud);
    if (first != rate_order_.end()) {
        std::rotate(rate_order_.begin(), first, first + 1);
    }
    status_.replay = !config_.replay_file.empty();
    status_.device = config_.device;
    status_.baud = current_baud();
    status_.baud_searching = !status_.replay && config_.baud == 0;
    update_description();
}

int GnssSource::current_baud() const {
    return config_.baud != 0 ? config_.baud : rate_order_[rate_index_];
}

void GnssSource::update_description() {
    if (status_.replay) {
        status_.description = "replay: " + config_.replay_file;
        return;
    }
    status_.description = (status_.device.empty() ? receiver_kind_name(config_.kind) : status_.device) + " @ " +
                          (status_.baud_searching ? "auto" : std::to_string(status_.baud));
}

GnssSource::~GnssSource() {
    stop();
}

void GnssSource::start() {
    if (running_.exchange(true)) {
        return;
    }
    if (!status_.replay) {
        power_on();
    }
    worker_ = std::thread([this] {
        if (status_.replay) {
            run_replay();
        }
        else {
            run_serial();
        }
    });
}

void GnssSource::stop() {
    if (!running_.exchange(false)) {
        return;
    }
    if (worker_.joinable()) {
        worker_.join();
    }
    power_restore();
}

size_t GnssSource::drain(std::vector<ReceivedLine>& out) {
    std::lock_guard<std::mutex> lock(mutex_);
    const size_t count = lines_.size();
    for (auto& line : lines_) {
        out.push_back(std::move(line));
    }
    lines_.clear();
    return count;
}

bool GnssSource::send(std::string bytes) {
    if (!config_.replay_file.empty()) {
        return false;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    outbox_ += bytes;
    return true;
}

GnssSourceStatus GnssSource::status() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return status_;
}

void GnssSource::push_line(std::string line) {
    std::lock_guard<std::mutex> lock(mutex_);
    status_.lines++;
    if (lines_.size() >= kMaxQueuedLines) {
        lines_.pop_front();
        status_.dropped_lines++;
    }
    lines_.push_back(ReceivedLine{std::move(line), realtime_us()});
}

void GnssSource::set_error(const std::string& error) {
    std::lock_guard<std::mutex> lock(mutex_);
    status_.error = error;
    if (!error.empty()) {
        status_.open = false;
    }
}

// The Cap's 5 V rail is a sysfs LED on the CardputerZero (group gpio can write it).
// Switch it on only if it is off, and switch it back off on exit only in that case,
// so another app's (or the user's) choice is left alone.
void GnssSource::power_on() {
    std::string value;
    if (!config_.uart_select_path.empty() && read_file(config_.uart_select_path, value) && value != "0" &&
        write_file(config_.uart_select_path, "0")) {
        uart_select_before_ = value;
    }
    if (!config_.other_power_path.empty() && read_file(config_.other_power_path, value)) {
        std::lock_guard<std::mutex> lock(mutex_);
        status_.other_powered = value != "0";
    }
    if (config_.power_path.empty() || !read_file(config_.power_path, value)) {
        return;  // not a CardputerZero, or no permission: just try the port
    }
    PowerState state = PowerState::AlreadyOn;
    if (value == "0") {
        power_switched_on_ = write_file(config_.power_path, "1");
        state = power_switched_on_ ? PowerState::SwitchedOn : PowerState::SwitchFailed;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    status_.power_switched_on = power_switched_on_;
    status_.power_state = state;
}

void GnssSource::power_restore() {
    if (power_switched_on_) {
        write_file(config_.power_path, "0");
        power_switched_on_ = false;
        std::lock_guard<std::mutex> lock(mutex_);
        status_.power_switched_on = false;
    }
    if (!uart_select_before_.empty()) {
        write_file(config_.uart_select_path, uart_select_before_.c_str());
        uart_select_before_.clear();
    }
}

// Another app may switch the rail off while we use it: Errant Map does it five
// minutes after it was closed, whoever needs the Cap by then. Worker thread.
void GnssSource::check_power(uint64_t now, uint64_t last_byte_ms) {
    if (config_.power_path.empty() || now - last_byte_ms < kSilenceMs || now - power_check_ms_ < kPowerCheckMs) {
        return;
    }
    power_check_ms_ = now;
    std::string value;
    if (!read_file(config_.power_path, value) || value != "0") {
        return;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    if (status_.power_lost >= kMaxPowerLost || !write_file(config_.power_path, "1")) {
        return;
    }
    power_switched_on_ = true;  // so it goes off again on exit
    status_.power_switched_on = true;
    status_.power_state = PowerState::SwitchedOn;
    status_.power_lost++;
}

int GnssSource::open_port(std::string& device) {
    device = config_.device;
    if (config_.kind == ReceiverKind::Usb) {
        const auto ports = usb_serial_ports(config_.dev_dir);
        device = ports.empty() ? "" : ports.front();
    }
    {
        std::lock_guard<std::mutex> lock(mutex_);
        status_.device = device;
        update_description();
    }
    if (device.empty()) {
        set_error("no USB serial port found");
        return -1;
    }
    const int fd = ::open(device.c_str(), O_RDWR | O_NOCTTY | O_NONBLOCK | O_CLOEXEC);
    const bool busy = fd < 0 && errno == EBUSY;
    if (fd < 0) {
        set_error(errno_text("open " + device));
    }
    {
        std::lock_guard<std::mutex> lock(mutex_);
        status_.port_busy = busy;
    }
    if (fd < 0) {
        return -1;
    }
    if (!set_baud(fd, current_baud())) {
        set_error(errno_text("set up " + device));
        ::close(fd);
        return -1;
    }
    return fd;
}

bool GnssSource::set_baud(int fd, int baud) {
    termios tio{};
    if (tcgetattr(fd, &tio) != 0) {
        return false;
    }
    cfmakeraw(&tio);
    tio.c_cflag |= CLOCAL | CREAD;
    tio.c_cflag &= ~(CSTOPB | PARENB | CRTSCTS);
    tio.c_cflag = (tio.c_cflag & ~CSIZE) | CS8;
    cfsetispeed(&tio, baud_constant(baud));
    cfsetospeed(&tio, baud_constant(baud));
    if (tcsetattr(fd, TCSANOW, &tio) != 0) {
        return false;
    }
    tcflush(fd, TCIFLUSH);
    std::lock_guard<std::mutex> lock(mutex_);
    status_.baud = baud;
    status_.baud_searching = config_.baud == 0 && !rate_found_;
    update_description();
    return true;
}

void GnssSource::handle_line(std::string line) {
    if (has_valid_nmea_checksum(line)) {
        trial_start_ms_ = 0;
        rate_found_ = true;
        std::lock_guard<std::mutex> lock(mutex_);
        status_.last_valid_ms = monotonic_ms();
        status_.unreadable_since_ms = 0;
        if (status_.baud_searching) {
            status_.baud_searching = false;
            update_description();
        }
    }
    else if (config_.baud == 0 && !rate_found_) {
        return;  // noise at a rate that is only being tried
    }
    push_line(std::move(line));
}

void GnssSource::run_serial() {
    std::string partial;
    while (running_) {
        std::string device;
        const int fd = open_port(device);
        if (fd < 0) {
            sleep_while(running_, 2000);
            continue;
        }
        trial_start_ms_ = 0;
        uint64_t last_byte_ms = 0;
        const uint64_t opened_ms = monotonic_ms();

        {
            std::lock_guard<std::mutex> lock(mutex_);
            status_.open = true;
            status_.error.clear();
            status_.opened_ms = monotonic_ms();
        }

        char buffer[512];
        while (running_) {
            // Pending commands for the receiver (small, written in one go).
            std::string pending;
            {
                std::lock_guard<std::mutex> lock(mutex_);
                pending.swap(outbox_);
            }
            if (!pending.empty()) {
                const ssize_t written = ::write(fd, pending.data(), pending.size());
                std::lock_guard<std::mutex> lock(mutex_);
                if (written < 0) {
                    status_.tx_error = errno_text("write");
                }
                else {
                    status_.tx_bytes += static_cast<uint64_t>(written);
                    status_.tx_error = static_cast<size_t>(written) == pending.size() ? "" : "short write";
                }
            }
            pollfd pfd{fd, POLLIN, 0};
            const int ready = ::poll(&pfd, 1, 200);
            if (ready < 0) {
                if (errno == EINTR) {
                    continue;
                }
                set_error(errno_text("poll"));
                break;
            }
            if (ready == 0) {
                check_power(monotonic_ms(), std::max(last_byte_ms, opened_ms));
                continue;
            }
            if (pfd.revents & (POLLERR | POLLHUP | POLLNVAL)) {
                set_error("serial port closed");
                break;
            }
            const ssize_t n = ::read(fd, buffer, sizeof(buffer));
            if (n < 0) {
                if (errno == EAGAIN || errno == EINTR) {
                    continue;
                }
                set_error(errno_text("read"));
                break;
            }
            if (n == 0) {
                continue;
            }
            const uint64_t now = monotonic_ms();
            const bool after_pause = now - last_byte_ms > kSilenceMs;
            {
                std::lock_guard<std::mutex> lock(mutex_);
                status_.bytes += static_cast<uint64_t>(n);
                status_.last_rx_ms = now;
                if (status_.unreadable_since_ms == 0 || after_pause) {
                    status_.unreadable_since_ms = now;
                }
            }
            if (trial_start_ms_ == 0 || after_pause) {
                trial_start_ms_ = now;
            }
            last_byte_ms = now;
            for (ssize_t i = 0; i < n; ++i) {
                const char c = buffer[i];
                if (c == '\n') {
                    if (!partial.empty()) {
                        handle_line(std::move(partial));
                    }
                    partial.clear();
                }
                else if (c != '\r') {
                    if (partial.size() < kMaxLineLength) {
                        partial.push_back(c);
                    }
                }
            }
            if (config_.baud == 0 && trial_start_ms_ != 0 &&
                now - trial_start_ms_ >= (rate_found_ ? kRateLostMs : kRateTrialMs)) {
                rate_found_ = false;
                rate_index_ = (rate_index_ + 1) % rate_order_.size();
                trial_start_ms_ = 0;
                partial.clear();
                if (!set_baud(fd, current_baud())) {
                    set_error(errno_text("set up " + device));
                    break;
                }
            }
        }
        ::close(fd);
        partial.clear();
        sleep_while(running_, 1000);
    }
}

void GnssSource::run_replay() {
    while (running_) {
        std::ifstream in(config_.replay_file);
        if (!in) {
            set_error(errno_text("open " + config_.replay_file));
            sleep_while(running_, 2000);
            continue;
        }
        {
            std::lock_guard<std::mutex> lock(mutex_);
            status_.open = true;
            status_.error.clear();
            if (status_.opened_ms == 0) {
                status_.opened_ms = monotonic_ms();
            }
        }

        // Emit one epoch per second: each RMC (after the first) starts a new epoch.
        bool seen_rmc = false;
        std::string line;
        while (running_ && std::getline(in, line)) {
            if (!line.empty() && line.back() == '\r') {
                line.pop_back();
            }
            if (line.empty() || line[0] == '#') {
                continue;
            }
            if (is_rmc(line)) {
                if (seen_rmc) {
                    sleep_while(running_, 1000);
                }
                seen_rmc = true;
            }
            {
                std::lock_guard<std::mutex> lock(mutex_);
                status_.bytes += line.size() + 2;
                status_.last_rx_ms = monotonic_ms();
                status_.last_valid_ms = status_.last_rx_ms;  // recordings are taken as they are
            }
            push_line(std::move(line));
        }
        if (!config_.replay_loop) {
            break;
        }
        sleep_while(running_, 1000);
    }
}

}  // namespace platform
