/*
 * SPDX-License-Identifier: MIT
 *
 * Line source for NMEA data: a serial port on the device, or a recorded file
 * replayed in real time (one epoch per second) for the desktop simulator.
 * Reading happens on a worker thread; the UI thread drains complete lines.
 */

#pragma once

#include <atomic>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace platform {

uint64_t monotonic_ms();

struct GnssSourceConfig {
    std::string device{"/dev/ttyS0"};
    int baud{115200};
    // Cap 5 V rail on the CardputerZero; empty disables power control.
    std::string power_path{"/sys/class/leds/ext_5v_out/brightness"};
    // When set, replay this file instead of opening the serial port.
    std::string replay_file;
    bool replay_loop{true};
};

// What GNSS Info found and did with the Cap's 5 V rail at start.
enum class PowerState {
    NotControlled,  // no power path (desktop, replay, not a CardputerZero)
    AlreadyOn,      // rail was on: the receiver may have kept its satellite data
    SwitchedOn,     // rail was off, switched on: the receiver starts cold
    SwitchFailed,   // rail was off and could not be switched on
};

struct GnssSourceStatus {
    bool replay{false};
    bool open{false};
    std::string description;  // "/dev/ttyS0 @ 115200" or "replay: file.nmea"
    std::string error;        // last open/read error, empty when fine
    uint64_t bytes{0};
    uint64_t lines{0};
    uint64_t dropped_lines{0};
    uint64_t tx_bytes{0};     // bytes written to the receiver
    std::string tx_error;     // last write error, empty when fine
    uint64_t last_rx_ms{0};   // monotonic ms of last byte, 0 = never
    uint64_t opened_ms{0};
    bool power_switched_on{false};  // we turned the 5 V rail on (and will turn it off)
    PowerState power_state{PowerState::NotControlled};
};

// A complete NMEA line and the wall-clock time (CLOCK_REALTIME, µs) at which
// its last byte was read, for comparing the system clock with GNSS time.
struct ReceivedLine {
    std::string text;
    int64_t realtime_us{0};
};

int64_t realtime_us();

class GnssSource {
public:
    explicit GnssSource(GnssSourceConfig config);
    ~GnssSource();

    GnssSource(const GnssSource&) = delete;
    GnssSource& operator=(const GnssSource&) = delete;

    void start();
    void stop();

    // Move all complete lines received so far into out (appends). Returns count.
    size_t drain(std::vector<ReceivedLine>& out);

    GnssSourceStatus status() const;

    // Queue bytes for the receiver (serial only; written by the worker
    // thread within ~200 ms). Returns false in replay mode.
    bool send(std::string bytes);
    const GnssSourceConfig& config() const { return config_; }

private:
    void run_serial();
    void run_replay();
    void push_line(std::string line);
    void set_error(const std::string& error);
    void power_on();
    void power_restore();

    GnssSourceConfig config_;
    std::thread worker_;
    std::atomic<bool> running_{false};

    mutable std::mutex mutex_;
    std::deque<ReceivedLine> lines_;
    std::string outbox_;
    GnssSourceStatus status_;
    bool power_switched_on_{false};
};

}  // namespace platform
