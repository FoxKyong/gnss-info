/*
 * SPDX-License-Identifier: MIT
 */

#include "gnss_source.h"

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

GnssSource::GnssSource(GnssSourceConfig config) : config_(std::move(config)) {
    status_.replay = !config_.replay_file.empty();
    status_.description = status_.replay
                              ? "replay: " + config_.replay_file
                              : config_.device + " @ " + std::to_string(config_.baud);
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
    if (config_.power_path.empty()) {
        return;
    }
    std::string value;
    if (!read_file(config_.power_path, value)) {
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
}

void GnssSource::run_serial() {
    std::string partial;
    while (running_) {
        const int fd = ::open(config_.device.c_str(), O_RDWR | O_NOCTTY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0) {
            set_error(errno_text("open " + config_.device));
            sleep_while(running_, 2000);
            continue;
        }

        termios tio{};
        if (tcgetattr(fd, &tio) != 0) {
            set_error(errno_text("tcgetattr"));
            ::close(fd);
            sleep_while(running_, 2000);
            continue;
        }
        cfmakeraw(&tio);
        tio.c_cflag |= CLOCAL | CREAD;
        tio.c_cflag &= ~(CSTOPB | PARENB | CRTSCTS);
        tio.c_cflag = (tio.c_cflag & ~CSIZE) | CS8;
        cfsetispeed(&tio, baud_constant(config_.baud));
        cfsetospeed(&tio, baud_constant(config_.baud));
        tcsetattr(fd, TCSANOW, &tio);
        tcflush(fd, TCIFLUSH);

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
            {
                std::lock_guard<std::mutex> lock(mutex_);
                status_.bytes += static_cast<uint64_t>(n);
                status_.last_rx_ms = monotonic_ms();
            }
            for (ssize_t i = 0; i < n; ++i) {
                const char c = buffer[i];
                if (c == '\n') {
                    if (!partial.empty()) {
                        push_line(std::move(partial));
                    }
                    partial.clear();
                }
                else if (c != '\r') {
                    if (partial.size() < kMaxLineLength) {
                        partial.push_back(c);
                    }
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
