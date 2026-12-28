/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "gnss_viewmodel.h"

#include "casic.h"
#include "gnss_geo.h"
#include "logger.h"
#include "process_scan.h"

#include <algorithm>
#include <cstdlib>
#include <ctime>
#include <filesystem>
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
constexpr uint64_t kRadioCheckPeriodMs = 5000;  // look for meshtasticd

const char* data_state_name(DataState state) {
    switch (state) {
        case DataState::PortError: return "port error";
        case DataState::NoData: return "no data";
        case DataState::Unreadable: return "unreadable data";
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
    auto_baud_ = source_->config().first_baud;
    source_status_ = source_->status();
}

GnssViewModel::~GnssViewModel() {
    stop_track();
    if (start_ms_ != 0) {
        log_summary("at exit", now_ms());
    }
    if (timer_) {
        lv_timer_delete(timer_);
        timer_ = nullptr;
    }
    end_source();
}

void GnssViewModel::end_source() {
    const bool switched_off = source_->status().power_switched_on;
    source_->stop();
    if (switched_off) {
        LOG_INFO("GNSS: {} 5 V switched off again (it was off when GNSS Info started)",
                 platform::receiver_kind_name(source_->config().kind));
    }
}

void GnssViewModel::start() {
    begin_source(platform::monotonic_ms());
    timer_ = lv_timer_create(poll_timer_cb, kPollPeriodMs, this);
}

void GnssViewModel::begin_source(uint64_t now) {
    source_->start();
    source_status_ = source_->status();
    log_power_state();
    start_ms_ = now;
    rate_window_start_ms_ = now;
    last_summary_ms_ = now;
}

void GnssViewModel::change_source(platform::GnssSourceConfig config) {
    config.first_baud = auto_baud_;
    pending_source_ = std::make_unique<platform::GnssSourceConfig>(std::move(config));
    pending_source_ms_ = now_ms();
}

void GnssViewModel::switch_source(uint64_t now) {
    const auto config = std::move(pending_source_);
    const auto& current = source_->config();
    if (config->kind == current.kind && config->device == current.device && config->baud == current.baud) {
        return;  // stepped through all choices back to the current one
    }
    log_summary("before the receiver change", now);
    end_source();
    source_ = std::make_unique<platform::GnssSource>(*config);
    LOG_INFO("GNSS source changed: {} (receiver: {})", source_->status().description,
             platform::receiver_kind_name(config->kind));

    // Nothing the old receiver reported may be shown as the new one's.
    parser_ = model::NmeaParser{};
    raw_lines_.clear();
    counters_.clear();
    course_ = model::CourseFilter{};
    trip_fixes_seen_ = 0;
    sat_policy_ = model::SatelliteOutputPolicy{};
    clock_offsets_.clear();
    clock_offset_min_s_ = clock_offset_last_s_ = std::numeric_limits<double>::quiet_NaN();
    logged_data_state_ = DataState::NoData;
    logged_first_data_ = logged_first_fix_ = logged_has_fix_ = logged_no_gsv_ = false;
    last_fix_log_ms_ = 0;
    summary_sentences_ = 0;
    rate_window_sentences_ = rate_window_fixes_ = 0;
    sentence_rate_ = fix_rate_ = 0.0;
    radio_pid_ = 0;
    last_radio_check_ms_ = 0;
    begin_source(now);
}

void GnssViewModel::log_power_state() const {
    using platform::PowerState;
    const auto& path = source_->config().power_path;
    const char* where = platform::receiver_kind_name(source_->config().kind);
    if (source_status_.other_powered) {
        LOG_WARN("GNSS: the Cap is powered, too, and shares the UART with the Grove port; if a Cap with a "
                 "receiver is attached, the two garble each other");
    }
    switch (source_status_.power_state) {
        case PowerState::NotControlled:
            return;
        case PowerState::AlreadyOn:
            LOG_INFO("GNSS: {} 5 V was already on; the receiver may still have satellite data (warm or hot start)",
                     where);
            return;
        case PowerState::SwitchedOn:
            LOG_INFO("GNSS: {} 5 V was off, switched it on (the first fix often takes a minute or more "
                     "outdoors)", where);
            return;
        case PowerState::SwitchFailed:
            LOG_WARN("GNSS: {} 5 V is off and could not be switched on ({}); no data unless something else powers it",
                     where, path);
            return;
    }
}

std::string GnssViewModel::start_kind() const {
    const std::string where = platform::receiver_kind_name(source_->config().kind);
    switch (source_status_.power_state) {
        case platform::PowerState::SwitchedOn: return " (" + where + " switched on)";
        case platform::PowerState::AlreadyOn: return " (" + where + " was already powered)";
        default: return "";
    }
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
    if (source_status_.unreadable_since_ms != 0 &&
        now_ms() - source_status_.unreadable_since_ms > kUnreadableTimeoutMs) {
        return DataState::Unreadable;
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
    if (pending_source_ && now - pending_source_ms_ >= kSourceChangeDelayMs) {
        switch_source(now);
    }
    scratch_.clear();
    source_->drain(scratch_);
    source_status_ = source_->status();
    if (source_->config().baud == 0 && !source_status_.replay && !source_status_.baud_searching &&
        source_status_.last_valid_ms != 0) {
        auto_baud_ = source_status_.baud;
    }

    const uint64_t sentences_before = parser_.state().stats.sentences_ok;
    const uint64_t fixes_before = parser_.state().stats.fixes;
    for (auto& received : scratch_) {
        auto& line = received.text;
        if (nmea_log_.is_open()) {
            nmea_log_.add_line(line);  // as received, also lines the parser rejects
        }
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
        sketch_.update(parser_.state(), now, gpx_.is_open());
        course_.update(parser_.state(), now);
        record_track(now);
    }
    if (gpx_.is_open() && now - last_track_flush_ms_ >= kTrackFlushMs) {
        last_track_flush_ms_ = now;
        std::string error;
        if (!gpx_.flush(error)) {
            fail_track(gpx_.path(), error);
        }
        else if (!nmea_log_.flush(error)) {
            fail_track(nmea_log_.path(), error);
        }
    }
    check_meshtastic_radio(now);
    log_events(now);
    manage_satellite_output(now);
    sample_history(now);

    if (!scratch_.empty() || now - last_publish_ms_ >= kIdlePublishMs) {
        parser_.prune(now, gsv_timeout_ms());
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

void GnssViewModel::check_meshtastic_radio(uint64_t now) {
    // USB receivers have a port of their own; the radio is on the Cap.
    if (is_replay() || source_->config().kind == platform::ReceiverKind::Usb ||
        (last_radio_check_ms_ != 0 && now - last_radio_check_ms_ < kRadioCheckPeriodMs)) {
        return;
    }
    last_radio_check_ms_ = now;
    const int pid = platform::find_process(kMeshtasticRadioProcess);
    if ((pid != 0) == (radio_pid_ != 0)) {
        radio_pid_ = pid;
        return;
    }
    radio_pid_ = pid;
    if (pid != 0) {
        LOG_WARN("GNSS: Meshtastic radio {} (pid {}) is running; it reads the same port ({}) and may switch "
                 "the receiver's satellite sentences off",
                 kMeshtasticRadioProcess, pid, source_status_.device);
        notify("Meshtastic radio is running", true);
    }
    else {
        LOG_INFO("GNSS: Meshtastic radio {} stopped", kMeshtasticRadioProcess);
        notify("Meshtastic radio stopped", false);
    }
}

std::string GnssViewModel::track_directory() {
    std::string base;
    if (const char* data = std::getenv("XDG_DATA_HOME"); data && *data == '/') {
        base = data;
    }
    else if (const char* home = std::getenv("HOME"); home && *home) {
        base = std::string(home) + "/.local/share";
    }
    else {
        return {};
    }
    return base + "/gnss-info/tracks";
}

std::string GnssViewModel::track_file_name() const {
    return std::filesystem::path(gpx_.path()).filename().string();
}

bool GnssViewModel::start_track() {
    if (gpx_.is_open()) {
        return true;
    }
    namespace fs = std::filesystem;
    const std::string dir = track_directory();
    std::error_code ec;
    if (dir.empty() || (fs::create_directories(dir, ec), ec)) {
        LOG_ERROR("GNSS: cannot create track directory {}: {}", dir, ec ? ec.message() : "no HOME");
        notify("Cannot create track folder", true);
        return false;
    }
    // Tracks are positions: only the user may read them.
    fs::permissions(fs::path(dir).parent_path(), fs::perms::owner_all, fs::perm_options::replace, ec);
    fs::permissions(dir, fs::perms::owner_all, fs::perm_options::replace, ec);

    const std::time_t now = std::time(nullptr);
    std::tm utc{};
    gmtime_r(&now, &utc);
    char stamp[32];
    std::strftime(stamp, sizeof(stamp), "%Y-%m-%d_%H%M%S", &utc);
    char name[64];
    std::strftime(name, sizeof(name), "GNSS Info %Y-%m-%d %H:%M:%S UTC", &utc);
    std::string error;
    for (int n = 1; n <= 9; ++n) {
        const std::string stem = dir + "/" + stamp + (n == 1 ? "" : "-" + std::to_string(n));
        const std::string file = stem + ".gpx";
        const std::string nmea_file = stem + ".nmea";
        if (fs::exists(file, ec) || fs::exists(nmea_file, ec)) {
            continue;  // two recordings within one second
        }
        if (gpx_.open(file, name, error)) {
            track_policy_.reset();
            last_track_flush_ms_ = now_ms();
            LOG_INFO("GNSS: track recording started: {}", file);
            notify("REC " + track_file_name(), false);
            if (record_nmea_) {
                if (nmea_log_.open(nmea_file, error)) {
                    LOG_INFO("GNSS: raw NMEA recording started: {}", nmea_file);
                }
                else {
                    // The track itself is fine: keep recording it.
                    LOG_ERROR("GNSS: cannot start raw NMEA recording: {}", error);
                    notify("Cannot create NMEA file", true);
                }
            }
            return true;
        }
        break;
    }
    if (error.empty()) {
        error = "too many recordings in one second";
    }
    LOG_ERROR("GNSS: cannot start track recording: {}", error);
    notify("Cannot create track file", true);
    return false;
}

void GnssViewModel::stop_track() {
    if (!gpx_.is_open()) {
        return;
    }
    const std::string path = gpx_.path();
    std::string error;
    if (nmea_log_.is_open()) {
        const std::string nmea_path = nmea_log_.path();
        if (nmea_log_.close(error)) {
            LOG_INFO("GNSS: raw NMEA recording stopped: {} lines, {:.1f} kB: {}", nmea_log_.lines(),
                     static_cast<double>(nmea_log_.bytes()) / 1024.0, nmea_path);
        }
        else {
            LOG_ERROR("GNSS: raw NMEA {} not completely written: {}", nmea_path, error);
        }
        error.clear();
    }
    if (!gpx_.close(error)) {
        LOG_ERROR("GNSS: track {} not completely written: {}", path, error);
        notify("Track not completely saved", true);
        return;
    }
    LOG_INFO("GNSS: track recording stopped: {} points, {} segments, {:.1f} kB: {}", gpx_.points(),
             gpx_.segments(), static_cast<double>(gpx_.bytes()) / 1024.0, path);
    notify("Track saved, " + std::to_string(gpx_.points()) + " points", false);
}

void GnssViewModel::record_track(uint64_t now) {
    if (!gpx_.is_open()) {
        return;
    }
    using Action = model::TrackPolicy::Action;
    const auto action = track_policy_.step(parser_.state(), now);
    if (action == Action::Skip) {
        return;
    }
    if (action == Action::NewSegmentPoint) {
        gpx_.new_segment();
    }
    gpx_.add_point(model::gpx_track_point(parser_.state()));
}

void GnssViewModel::fail_track(std::string path, const std::string& error) {
    // Usually a full or failing card: stop both files.
    std::string ignored;
    gpx_.close(ignored);
    nmea_log_.close(ignored);
    LOG_ERROR("GNSS: track recording stopped, cannot write {}: {}", path, error);
    notify("Track write failed, stopped", true);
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
    if (st.first_sentence_ms == 0 || now - st.first_sentence_ms < gsv_timeout_ms()) {
        return false;
    }
    for (const auto& counter : counters_) {
        const auto& a = counter.address;
        if (a.size() >= 3 && a.compare(a.size() - 3, 3, "GSV") == 0 &&
            now - counter.last_ms < gsv_timeout_ms()) {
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

    if (source_status_.power_lost > logged_power_lost_) {
        LOG_WARN("GNSS: another app switched {} 5 V off, switched on again ({}x)",
                 platform::receiver_kind_name(source_->config().kind), source_status_.power_lost);
        notify("Another app cut the power; on again", true);
    }
    logged_power_lost_ = source_status_.power_lost;

    const DataState data = data_state();
    if (data != logged_data_state_) {
        if (data == DataState::PortError) {
            LOG_ERROR("GNSS port error: {}", source_status_.error);
        }
        else if (data == DataState::NoData && logged_data_state_ == DataState::Receiving) {
            LOG_WARN("GNSS: no data for {:.0f} s", seconds_between(source_status_.last_rx_ms, now));
        }
        else if (data == DataState::Unreadable) {
            LOG_WARN("GNSS: data arrives but no valid NMEA sentence ({}, {} baud{})", source_status_.device,
                     source_status_.baud, source_status_.baud_searching ? ", searching the rate" : "");
        }
        else if (data == DataState::Receiving && logged_first_data_) {
            LOG_INFO("GNSS: data back");
        }
        logged_data_state_ = data;
    }
    if (!logged_first_data_ && st.first_sentence_ms != 0) {
        LOG_INFO("GNSS: first valid sentence {} after {:.1f} s ({})", st.last_sentence,
                 seconds_between(start_ms_, st.first_sentence_ms), source_status_.description);
        logged_first_data_ = true;
    }
    // The first fix is timed from RMC, which comes before GGA in each epoch; the label and the
    // satellite count come from GGA, so wait until GGA agrees (or 2 s) to log a consistent line.
    if (!logged_first_fix_ && st.first_fix_ms != 0 && (s.has_fix() || now - st.first_fix_ms >= 2000)) {
        LOG_INFO("GNSS: first fix {} after {:.1f} s{}, used {}/{}", s.fix_label(),
                 seconds_between(start_ms_, st.first_fix_ms), start_kind(), s.satellites_used(),
                 s.satellites_in_view());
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
                     gsv_timeout_ms() / 1000, recent_sentence_types());
        }
        else if (data_state() == DataState::Receiving &&
                 gsv_received_since(now > gsv_timeout_ms() ? now - gsv_timeout_ms() : 0)) {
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
