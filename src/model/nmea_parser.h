/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * NMEA 0183 parser (up to 4.11: signal ids in GSV, system ids in GSA).
 * Handles RMC, GGA, GSA, GSV, VTG, GLL, ZDA, GST and TXT from any talker.
 */

#pragma once

#include "gnss_state.h"

#include <array>
#include <string>
#include <string_view>
#include <vector>

namespace model {

class NmeaParser {
public:
    enum class Result {
        Ok,
        ChecksumError,
        Malformed,
        Unsupported,
    };

    // Feed one line (with or without trailing CR/LF). now_ms is a monotonic clock.
    Result feed(std::string_view line, uint64_t now_ms);

    // Forget satellites not reported for stale_ms (e.g. a system disappeared).
    void prune(uint64_t now_ms, uint64_t stale_ms = 5000);

    void reset();

    const GnssState& state() const { return state_; }

    // Exposed for tests and tools.
    static bool verify_checksum(std::string_view line, bool& has_checksum);
    static double parse_coordinate(std::string_view value, std::string_view hemisphere);
    static GnssSystem system_from_talker(std::string_view talker, int prn);
    static GnssSystem system_from_gsa_id(int system_id);

private:
    using Fields = std::vector<std::string_view>;

    struct GsvGroup {
        bool active{false};
        int total{0};
        int next{1};
        std::vector<Satellite> sats;  // snr stored in slot [signal]
    };

    Result handle_rmc(const Fields& f, uint64_t now_ms);
    Result handle_gga(const Fields& f, uint64_t now_ms);
    Result handle_gsa(std::string_view talker, const Fields& f);
    Result handle_gsv(std::string_view talker, const Fields& f, uint64_t now_ms);
    Result handle_vtg(const Fields& f);
    Result handle_gll(const Fields& f, uint64_t now_ms);
    Result handle_zda(const Fields& f);
    Result handle_gst(const Fields& f);
    Result handle_txt(const Fields& f);

    bool parse_time(std::string_view value);
    void note_epoch(std::string_view time_field);
    void apply_gsv_group(GnssSystem system, int signal, GsvGroup& group, uint64_t now_ms);
    void apply_used_flags();

    GnssState state_;
    // GSV assembly per (talker system, signal id).
    std::array<std::array<GsvGroup, kMaxSignals>, kGnssSystemCount> gsv_groups_{};
    // GSA used PRNs per system, replaced on the first GSA of each epoch.
    std::array<std::vector<int>, kGnssSystemCount> used_prns_{};
    std::array<uint32_t, kGnssSystemCount> used_epoch_{};
    std::array<uint64_t, kGnssSystemCount> system_seen_ms_{};
    uint32_t epoch_{0};
    std::string last_epoch_time_;
    bool gga_seen_{false};
};

}  // namespace model
