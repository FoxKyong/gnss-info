/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Line source for NMEA data: a serial port on the device, or a recorded file
 * replayed in real time (one epoch per second) for the desktop simulator.
 * Reading happens on a worker thread; the UI thread drains complete lines.
 */

#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace platform {

uint64_t monotonic_ms();

// Where the receiver is attached; see receiver_config.h for what each needs.
enum class ReceiverKind { Cap, Grove, Usb, Path };

const char* receiver_kind_name(ReceiverKind kind);  // "Cap", "Grove", "USB", "Port"

struct GnssSourceConfig {
    ReceiverKind kind{ReceiverKind::Cap};
    // Serial port. Usb: ignored, the first USB serial port is looked up on
    // every open, so the receiver may be plugged in later or come back.
    std::string device{"/dev/ttyS0"};
    std::string dev_dir{"/dev"};  // where USB ports are looked up
    int baud{115200};             // 0 = find the rate by listening
    int first_baud{0};            // the rate to try first then, 0 = the usual order
    // 5 V rail of the connector on the CardputerZero; empty disables power control.
    std::string power_path{"/sys/class/leds/ext_5v_out/brightness"};
    // Switch that must be 0 for UART on the connector (Grove: 1 = I2C); empty = none.
    std::string uart_select_path;
    // 5 V rail of the other connector on the same UART, only checked: two
    // powered receivers on one line garble each other.
    std::string other_power_path;
    // When set, replay this file instead of opening the serial port.
    std::string replay_file;
    bool replay_loop{true};
};

// What GNSS Info found and did with the Cap's 5 V rail at start.
enum class PowerState {
    NotControlled,  // no power path (desktop, replay, not a CardputerZero)
    AlreadyOn,      // rail was on: the receiver may have kept its satellite data
    SwitchedOn,     // rail was off, switched on by GNSS Info
    SwitchFailed,   // rail was off and could not be switched on
};

struct GnssSourceStatus {
    bool replay{false};
    bool open{false};
    std::string description;  // "/dev/ttyS0 @ 115200", "USB @ auto" or "replay: file.nmea"
    std::string error;        // last open/read error, empty when fine
    uint64_t bytes{0};
    uint64_t lines{0};
    uint64_t dropped_lines{0};
    uint64_t tx_bytes{0};     // bytes written to the receiver
    std::string tx_error;     // last write error, empty when fine
    uint64_t last_rx_ms{0};   // monotonic ms of last byte, 0 = never
    uint64_t opened_ms{0};
    // Rate in use. While searching it is the one being tried.
    std::string device;
    int baud{0};
    bool baud_searching{false};   // automatic rate, no valid sentence yet
    uint64_t last_valid_ms{0};    // last line with a correct NMEA checksum, 0 = never
    uint64_t unreadable_since_ms{0};  // first byte after the last valid line or a pause, 0 = none
    bool other_powered{false};    // the other connector on this UART has power, too
    bool power_switched_on{false};  // we turned the 5 V rail on (and will turn it off)
    PowerState power_state{PowerState::NotControlled};
    int power_lost{0};  // times something else switched the rail off and we switched it on again
    bool port_busy{false};  // another program has the port for itself (TIOCEXCL)
};

// A complete NMEA line and the wall-clock time (CLOCK_REALTIME, µs) at which
// its last byte was read, for comparing the system clock with GNSS time.
struct ReceivedLine {
    std::string text;
    int64_t realtime_us{0};
};

int64_t realtime_us();

// "$...*hh" with a correct checksum. Stricter than the parser, which also
// takes lines without one: noise at a wrong baud rate must not pass.
bool has_valid_nmea_checksum(const std::string& line);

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
    int open_port(std::string& device);  // fd, or -1 with the error set
    bool set_baud(int fd, int baud);
    void handle_line(std::string line);
    void run_replay();
    void push_line(std::string line);
    void set_error(const std::string& error);
    void power_on();
    void power_restore();
    void check_power(uint64_t now, uint64_t last_byte_ms);
    int current_baud() const;
    void update_description();  // call with mutex_ held

    GnssSourceConfig config_;
    std::thread worker_;
    std::atomic<bool> running_{false};

    mutable std::mutex mutex_;
    std::deque<ReceivedLine> lines_;
    std::string outbox_;
    GnssSourceStatus status_;
    bool power_switched_on_{false};
    uint64_t power_check_ms_{0};  // worker thread only
    std::string uart_select_before_;  // value to restore, empty = not changed

    // Automatic baud rate, worker thread only.
    std::array<int, 9> rate_order_;  // every rate of kBaudRates
    size_t rate_index_{0};
    bool rate_found_{false};
    uint64_t trial_start_ms_{0};  // first byte at this rate after the last valid line, 0 = none
};

}  // namespace platform
