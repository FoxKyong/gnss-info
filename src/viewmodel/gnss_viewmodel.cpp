/*
 * SPDX-License-Identifier: MIT
 */

#include "gnss_viewmodel.h"

#include "casic.h"
#include "gnss_geo.h"
#include "logger.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <unistd.h>
#include <cstdio>
#include <string_view>

namespace viewmodel {
namespace {

constexpr uint32_t kPollPeriodMs = 100;
constexpr uint64_t kIdlePublishMs = 1000;  // refresh ages/clock even without data
constexpr uint64_t kRateWindowMs = 3000;
constexpr uint64_t kSummaryPeriodMs = 60000;   // periodic journal summary
constexpr uint64_t kFixLogMinGapMs = 30000;     // rate limit for fix lost/regained lines

const char* data_state_name(DataState state) {
    switch (state) {
        case DataState::PortError: return "port error";
        case DataState::NoData: return "no data";
        case DataState::Receiving: return "receiving";
    }
    return "?";
}

double seconds_between(uint64_t from, uint64_t to) {
    return static_cast<double>(to - from) / 1000.0;
}

}  // namespace

GnssViewModel::GnssViewModel(platform::GnssSourceConfig config)
    : source_(std::make_unique<platform::GnssSource>(std::move(config))) {
    source_status_ = source_->status();
}

GnssViewModel::~GnssViewModel() {
    if (start_ms_ != 0) {
        log_summary("at exit", now_ms());
    }
    if (timer_) {
        lv_timer_delete(timer_);
        timer_ = nullptr;
    }
    source_->stop();
}

void GnssViewModel::start() {
    source_->start();
    start_ms_ = platform::monotonic_ms();
    rate_window_start_ms_ = start_ms_;
    last_summary_ms_ = start_ms_;
    timer_ = lv_timer_create(poll_timer_cb, kPollPeriodMs, this);
}

uint64_t GnssViewModel::now_ms() const {
    return platform::monotonic_ms();
}

DataState GnssViewModel::data_state() const {
    if (!source_status_.open && !source_status_.error.empty()) {
        return DataState::PortError;
    }
    if (source_status_.last_rx_ms == 0 || now_ms() - source_status_.last_rx_ms > kNoDataTimeoutMs) {
        return DataState::NoData;
    }
    return DataState::Receiving;
}

void GnssViewModel::poll_timer_cb(lv_timer_t* timer) {
    auto* self = static_cast<GnssViewModel*>(lv_timer_get_user_data(timer));
    if (self) {
        self->poll();
    }
}

void GnssViewModel::poll() {
    const uint64_t now = now_ms();
    scratch_.clear();
    source_->drain(scratch_);
    source_status_ = source_->status();

    const uint64_t sentences_before = parser_.state().stats.sentences_ok;
    const uint64_t fixes_before = parser_.state().stats.fixes;
    for (auto& received : scratch_) {
        auto& line = received.text;
        const auto result = parser_.feed(line, now);
        if (result == model::NmeaParser::Result::Ok || result == model::NmeaParser::Result::Unsupported) {
            count_sentence(line, now);
        }
        if (result == model::NmeaParser::Result::Ok) {
            note_clock(line, received.realtime_us);
        }
        if (!raw_paused_) {
            raw_lines_.push_back(RawLine{std::move(line), result});
            if (raw_lines_.size() > kRawLineHistory) {
                raw_lines_.pop_front();
            }
        }
    }
    rate_window_sentences_ += parser_.state().stats.sentences_ok - sentences_before;
    rate_window_fixes_ += parser_.state().stats.fixes - fixes_before;
    if (now - rate_window_start_ms_ >= kRateWindowMs) {
        const double seconds = static_cast<double>(now - rate_window_start_ms_) / 1000.0;
        sentence_rate_ = static_cast<double>(rate_window_sentences_) / seconds;
        fix_rate_ = static_cast<double>(rate_window_fixes_) / seconds;
        rate_window_start_ms_ = now;
        rate_window_sentences_ = 0;
        rate_window_fixes_ = 0;
    }

    // Trip after the whole batch: the epoch's GGA/GSA (altitude, HDOP) follow its RMC.
    if (parser_.state().stats.fixes != trip_fixes_seen_) {
        trip_fixes_seen_ = parser_.state().stats.fixes;
        trip_.update(parser_.state(), now);
    }
    log_events(now);
    manage_satellite_output(now);
    sample_history(now);

    if (!scratch_.empty() || now - last_publish_ms_ >= kIdlePublishMs) {
        parser_.prune(now);
        last_publish_ms_ = now;
        revision_.set(revision_.value() + 1);
    }
}

void GnssViewModel::count_sentence(const std::string& line, uint64_t now) {
    // "$GNRMC,..." -> "GNRMC"
    const auto comma = line.find(',');
    const auto star = line.find('*');
    const auto end = std::min(comma, star);
    if (line.size() < 2 || end == std::string::npos || end <= 1) {
        return;
    }
    const std::string_view address(line.data() + 1, std::min<size_t>(end - 1, 8));
    for (auto& counter : counters_) {
        if (counter.address == address) {
            ++counter.count;
            counter.last_ms = now;
            return;
        }
    }
    if (counters_.size() < 48) {
        counters_.push_back(SentenceCounter{std::string(address), 1, now});
    }
}

void GnssViewModel::notify(std::string text, bool problem) {
    notice_text_ = std::move(text);
    notice_problem_ = problem;
    ++notice_serial_;
}

bool GnssViewModel::gsv_received_since(uint64_t since) const {
    for (const auto& counter : counters_) {
        const auto& a = counter.address;
        if (a.size() >= 3 && a.compare(a.size() - 3, 3, "GSV") == 0 && counter.last_ms > since) {
            return true;
        }
    }
    return false;
}

void GnssViewModel::manage_satellite_output(uint64_t now) {
    using Policy = model::SatelliteOutputPolicy;
    Policy::Input in;
    in.now_ms = now;
    in.allowed = auto_satellite_output_ && !is_replay();
    in.sentences_missing = in.allowed && satellite_sentences_missing();
    in.gsv_since_request = sat_policy_.state() == Policy::State::Requested &&
                           gsv_received_since(sat_policy_.last_request_ms());
    switch (sat_policy_.step(in)) {
        case Policy::Action::None:
            return;
        case Policy::Action::Enabled:
            LOG_INFO("GNSS: receiver outputs satellite sentences again after $PCAS03 (not saved; lasts until power-off)");
            notify("Satellite output enabled", false);
            return;
        case Policy::Action::GaveUp:
            LOG_WARN("GNSS: receiver did not start GSV after {} x $PCAS03 (not a CASIC receiver, or port busy?)",
                     sat_policy_.attempts());
            notify("Receiver ignored the request", true);
            return;
        case Policy::Action::Send:
            break;
    }
    const std::string command = model::casic_enable_satellite_sentences();
    if (!source_->send(command)) {
        return;
    }
    sat_policy_.sent(now);
    LOG_INFO("GNSS: no GSV, receiver sends only {}; sent {} (attempt {}, RAM only, not saved)",
             recent_sentence_types(), command.substr(0, command.size() - 2), sat_policy_.attempts());
    if (sat_policy_.attempts() == 1) {
        notify("Enabling satellite output...", false);
    }
}

bool GnssViewModel::satellite_sentences_missing() const {
    if (data_state() != DataState::Receiving) {
        return false;
    }
    const uint64_t now = now_ms();
    const auto& st = parser_.state().stats;
    if (st.first_sentence_ms == 0 || now - st.first_sentence_ms < kSatelliteSentenceTimeoutMs) {
        return false;
    }
    for (const auto& counter : counters_) {
        const auto& a = counter.address;
        if (a.size() >= 3 && a.compare(a.size() - 3, 3, "GSV") == 0 &&
            now - counter.last_ms < kSatelliteSentenceTimeoutMs) {
            return false;
        }
    }
    return true;
}

std::string GnssViewModel::recent_sentence_types() const {
    const uint64_t now = now_ms();
    std::string types;
    for (const auto& counter : counters_) {
        if (now - counter.last_ms < 3000) {
            if (!types.empty()) types += ", ";
            types += counter.address;
        }
    }
    return types.empty() ? std::string("none") : types;
}

// Memory for long runs on the device (~80 MiB free there): LVGL's own heap
// and the resident size of the process.
void GnssViewModel::log_memory() const {
    long rss_pages = 0;
    if (FILE* statm = std::fopen("/proc/self/statm", "r")) {
        long size_pages = 0;
        if (std::fscanf(statm, "%ld %ld", &size_pages, &rss_pages) != 2) {
            rss_pages = 0;
        }
        std::fclose(statm);
    }
    const double rss_mib = static_cast<double>(rss_pages) * static_cast<double>(sysconf(_SC_PAGESIZE)) / 1048576.0;
#if LV_USE_STDLIB_MALLOC == LV_STDLIB_BUILTIN
    lv_mem_monitor_t mon;
    lv_mem_monitor(&mon);
    LOG_INFO("memory: process RSS {:.1f} MiB | LVGL heap used {} kB ({}%), max {} kB, frag {}%",
             rss_mib, (mon.total_size - mon.free_size) / 1024, mon.used_pct, mon.max_used / 1024, mon.frag_pct);
#else
    LOG_INFO("memory: process RSS {:.1f} MiB", rss_mib);
#endif
}

void GnssViewModel::log_summary(const char* what, uint64_t now) {
    const auto& s = parser_.state();
    const auto& st = s.stats;
    std::string fix = s.fix_label();
    if (s.has_fix() && !std::isnan(s.hdop)) {
        char text[24];
        std::snprintf(text, sizeof(text), " HDOP %.1f", s.hdop);
        fix += text;
    }
    int tracked = 0;
    int snr_sum = 0;
    for (const auto& sat : s.satellites) {
        if (sat.best_snr() > 0) {
            ++tracked;
            snr_sum += sat.best_snr();
        }
    }
    LOG_INFO("GNSS {} ({:.0f} s): {} | sentences ok {} (+{}), crc {}, bad {}, other {} | "
             "sats view {} tracked {} used {}, mean C/N0 {} | fix {}, fixes {}",
             what, seconds_between(start_ms_, now), data_state_name(data_state()), st.sentences_ok,
             st.sentences_ok - summary_sentences_, st.checksum_errors, st.malformed, st.unsupported,
             s.satellites_in_view(), tracked, s.satellites_used(), tracked ? snr_sum / tracked : 0, fix,
             st.fixes);
    summary_sentences_ = st.sentences_ok;
    log_memory();
}

void GnssViewModel::log_events(uint64_t now) {
    const auto& s = parser_.state();
    const auto& st = s.stats;

    const DataState data = data_state();
    if (data != logged_data_state_) {
        if (data == DataState::PortError) {
            LOG_ERROR("GNSS port error: {}", source_status_.error);
        }
        else if (data == DataState::NoData && logged_data_state_ == DataState::Receiving) {
            LOG_WARN("GNSS: no data for {:.0f} s", seconds_between(source_status_.last_rx_ms, now));
        }
        else if (data == DataState::Receiving && logged_first_data_) {
            LOG_INFO("GNSS: data back");
        }
        logged_data_state_ = data;
    }
    if (!logged_first_data_ && st.first_sentence_ms != 0) {
        LOG_INFO("GNSS: first valid sentence {} after {:.1f} s", st.last_sentence,
                 seconds_between(start_ms_, st.first_sentence_ms));
        logged_first_data_ = true;
    }
    if (!logged_first_fix_ && st.first_fix_ms != 0) {
        LOG_INFO("GNSS: first fix {} after {:.1f} s, used {}/{}", s.fix_label(),
                 seconds_between(start_ms_, st.first_fix_ms), s.satellites_used(), s.satellites_in_view());
        logged_first_fix_ = true;
        logged_has_fix_ = true;
        last_fix_log_ms_ = now;
    }
    else if (logged_first_fix_ && s.has_fix() != logged_has_fix_ && now - last_fix_log_ms_ >= kFixLogMinGapMs) {
        LOG_INFO("GNSS: fix {} ({}), used {}/{}", s.has_fix() ? "regained" : "lost", s.fix_label(),
                 s.satellites_used(), s.satellites_in_view());
        logged_has_fix_ = s.has_fix();
        last_fix_log_ms_ = now;
    }

    const bool no_gsv = satellite_sentences_missing();
    if (no_gsv != logged_no_gsv_) {
        if (no_gsv) {
            LOG_WARN("GNSS: no satellite sentences (GSV) for {} s; receiver outputs only: {}",
                     kSatelliteSentenceTimeoutMs / 1000, recent_sentence_types());
        }
        else if (data_state() == DataState::Receiving &&
                 gsv_received_since(now > kSatelliteSentenceTimeoutMs ? now - kSatelliteSentenceTimeoutMs : 0)) {
            // Only when GSV really came back, not when all data stopped (logged separately).
            LOG_INFO("GNSS: satellite sentences (GSV) arriving again");
        }
        logged_no_gsv_ = no_gsv;
    }

    if (now - last_summary_ms_ >= kSummaryPeriodMs) {
        log_summary("summary", now);
        last_summary_ms_ = now;
    }
}

void GnssViewModel::sample_history(uint64_t now) {
    if (now - last_sample_ms_ < 1000) {
        return;
    }
    // Keep a steady 1 Hz grid even if polls jitter.
    last_sample_ms_ = last_sample_ms_ == 0 || now - last_sample_ms_ > 2000 ? now : last_sample_ms_ + 1000;
    const auto& s = parser_.state();
    HistorySample sample;
    if (data_state() == DataState::Receiving) {
        int tracked = 0;
        int sum = 0;
        for (const auto& sat : s.satellites) {
            if (sat.best_snr() > 0) {
                ++tracked;
                sum += sat.best_snr();
            }
        }
        sample.view = static_cast<uint8_t>(std::min(255, s.satellites_in_view()));
        sample.tracked = static_cast<uint8_t>(std::min(255, tracked));
        sample.used = static_cast<uint8_t>(std::min(255, s.satellites_used()));
        sample.mean_cn0 = tracked ? static_cast<float>(sum) / static_cast<float>(tracked) : 0.0f;
        if (s.has_fix()) {
            sample.fix = static_cast<uint8_t>(s.fix_mode >= 3 ? 3 : 2);
            sample.hdop = std::isnan(s.hdop) ? 0.0f : static_cast<float>(s.hdop);
        }
        else if (s.position_valid) {
            sample.fix = 1;
        }
    }
    history_.push_back(sample);
    ++history_taken_;
    if (history_.size() > kHistorySeconds) {
        history_.pop_front();
    }
}

void GnssViewModel::note_clock(const std::string& line, int64_t realtime_us) {
    // "$xxRMC" starts the AT6668 epoch; earlier output means less delay.
    if (is_replay() || line.size() < 7 || line.compare(3, 3, "RMC") != 0) {
        return;
    }
    const auto& s = parser_.state();
    if (!s.time_valid || !s.date_valid || s.rmc_status != 'A') {
        return;  // before a fix the receiver time may still be unsettled
    }
    const double gnss_s = static_cast<double>(model::days_from_civil(s.year, s.month, s.day)) * 86400.0 +
                          s.hour * 3600.0 + s.minute * 60.0 + s.second;
    const double offset = static_cast<double>(realtime_us) / 1e6 - gnss_s;
    clock_offset_last_s_ = offset;
    clock_offsets_.push_back(offset);
    if (clock_offsets_.size() > 30) {
        clock_offsets_.pop_front();
    }
    clock_offset_min_s_ = *std::min_element(clock_offsets_.begin(), clock_offsets_.end());
}

}  // namespace viewmodel
