/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Bridges the NMEA line source (worker thread) and the parser to the UI thread.
 * Views observe revision_subject() and read state() when it changes.
 */

#pragma once

#include "course_filter.h"
#include "gnss_source.h"
#include "nmea_parser.h"
#include "satellite_output.h"
#include "track.h"
#include "track_sketch.h"
#include "trip.h"
#include "subjects.h"

#include "lvgl.h"

#include <deque>
#include <limits>
#include <memory>
#include <string>
#include <vector>

namespace viewmodel {

enum class DataState {
    PortError,  // cannot open the port / file
    NoData,     // open, but nothing received recently
    Unreadable, // bytes arrive, but no valid NMEA sentence (wrong baud rate, not a GNSS receiver)
    Receiving,  // NMEA arriving
};

// One received line, with how the parser took it (for the NMEA monitor).
struct RawLine {
    std::string text;
    model::NmeaParser::Result result{model::NmeaParser::Result::Ok};
};

// Per sentence address ("GNRMC", "GPGSV", ...), checksum-valid lines only.
struct SentenceCounter {
    std::string address;
    uint64_t count{0};
    uint64_t last_ms{0};
};

// One sample per second for the history graphs.
struct HistorySample {
    uint8_t view{0};
    uint8_t tracked{0};
    uint8_t used{0};
    uint8_t fix{0};        // 0 none, 1 estimated, 2 = 2D, 3 = 3D
    float mean_cn0{0.0f};  // tracked satellites, 0 if none
    float hdop{0.0f};      // 0 when no fix
};

class GnssViewModel {
public:
    explicit GnssViewModel(platform::GnssSourceConfig config);
    ~GnssViewModel();

    GnssViewModel(const GnssViewModel&) = delete;
    GnssViewModel& operator=(const GnssViewModel&) = delete;

    void start();

    // Switch to another receiver. Applied kSourceChangeDelayMs after the last
    // call, so stepping through the choices in Settings does not switch the
    // power of every connector on the way. Trip, history and a running track go on.
    void change_source(platform::GnssSourceConfig config);
    bool source_change_pending() const { return pending_source_ != nullptr; }
    // Rate the automatic search found last, also in an earlier run; 0 = none.
    int auto_baud() const { return auto_baud_; }
    const platform::GnssSourceConfig& source_config() const { return source_->config(); }
    static constexpr uint64_t kSourceChangeDelayMs = 1500;

    lv_subject_t* revision_subject() { return revision_.native(); }

    const model::GnssState& state() const { return parser_.state(); }
    const platform::GnssSourceStatus& source_status() const { return source_status_; }
    const std::deque<RawLine>& raw_lines() const { return raw_lines_; }
    const std::vector<SentenceCounter>& sentence_counters() const { return counters_; }
    uint64_t start_ms() const { return start_ms_; }

    // Data arrives but no GSV for gsv_timeout_ms() (e.g. another app
    // set the receiver to output only RMC/GGA): satellite pages have nothing to show.
    bool satellite_sentences_missing() const;
    // Addresses received within the last few seconds, e.g. "GNRMC, GNGGA".
    std::string recent_sentence_types() const;
    // The Cap's AT6668 sends GSV every second. Others may send it less often to
    // save bandwidth (MediaTek: usually every 5th epoch), so they get longer.
    static constexpr uint64_t kCapGsvTimeoutMs = 5000;
    static constexpr uint64_t kOtherGsvTimeoutMs = 12000;
    uint64_t gsv_timeout_ms() const {
        return source_->config().kind == platform::ReceiverKind::Cap ? kCapGsvTimeoutMs : kOtherGsvTimeoutMs;
    }

    // When GSV is missing, ask a CASIC receiver to output GSA/GSV again
    // ($PCAS03, not saved to its flash). Config: [gnss] auto_satellite_output.
    void set_auto_satellite_output(bool enabled) { auto_satellite_output_ = enabled; }
    bool auto_satellite_output() const { return auto_satellite_output_; }
    model::SatelliteOutputPolicy::State satellite_output_state() const { return sat_policy_.state(); }
    int satellite_requests_sent() const { return sat_policy_.total_sent(); }

    // MeshZero's radio process (meshtasticd) also reads the receiver's port and
    // sets the receiver to RMC and GGA only when it starts. Checked every few seconds.
    bool meshtastic_radio_running() const { return radio_pid_ != 0; }
    static constexpr const char* kMeshtasticRadioProcess = "meshtasticd";

    // Short user-facing notices (toast); the serial changes with each new one.
    uint32_t notice_serial() const { return notice_serial_; }
    const std::string& notice_text() const { return notice_text_; }
    bool notice_is_problem() const { return notice_problem_; }

    // Pause the NMEA monitor history (parsing continues).
    void set_raw_paused(bool paused) { raw_paused_ = paused; }
    bool raw_paused() const { return raw_paused_; }
    DataState data_state() const;
    uint64_t now_ms() const;

    // Sentences per second over the last few seconds.
    double sentence_rate() const { return sentence_rate_; }
    double fix_rate() const { return fix_rate_; }

    const std::deque<HistorySample>& history() const { return history_; }
    uint64_t history_samples_taken() const { return history_taken_; }  // grows past the window
    static constexpr size_t kHistorySeconds = 15 * 60;

    // Smoothed course over ground, only while moving (see CourseFilter);
    // NaN otherwise. Use this for display, not state().course_deg.
    double course_deg() const { return course_.course_deg(); }
    bool course_valid() const { return course_.valid(); }

    const model::TripTracker& trip() const { return trip_; }
    // The way since the start or the last reset, for the Track page.
    const model::TrackSketch& track_sketch() const { return sketch_; }
    void reset_trip() {
        trip_.reset();
        sketch_.reset();
    }

    // GPX track recording into track_directory(); one file per recording,
    // flushed every kTrackFlushMs and closed on stop or exit.
    bool start_track();  // false when the file cannot be created (notice shown)
    void stop_track();
    bool track_recording() const { return gpx_.is_open(); }
    uint64_t track_points() const { return gpx_.points(); }
    // Also keep every received line in a .nmea file next to the GPX (same
    // name), for replaying the recording. Applies from the next start_track().
    // Config: [gnss] record_nmea.
    void set_record_nmea(bool enabled) { record_nmea_ = enabled; }
    bool record_nmea() const { return record_nmea_; }
    bool nmea_recording() const { return nmea_log_.is_open(); }
    std::string track_file_name() const;
    static std::string track_directory();  // $XDG_DATA_HOME/gnss-info/tracks
    static constexpr uint64_t kTrackFlushMs = 10000;

    // System clock minus GNSS time of the epoch, from the RMC that starts each
    // epoch: includes the receiver's output delay and serial transfer, so the
    // minimum over recent epochs is the best estimate. NaN when unknown or replay.
    double clock_offset_s() const { return clock_offset_min_s_; }
    double clock_offset_last_s() const { return clock_offset_last_s_; }
    bool is_replay() const { return !source_->config().replay_file.empty(); }

    static constexpr size_t kRawLineHistory = 120;
    static constexpr uint64_t kNoDataTimeoutMs = 3000;
    static constexpr uint64_t kUnreadableTimeoutMs = 4000;

private:
    static void poll_timer_cb(lv_timer_t* timer);
    void poll();
    void count_sentence(const std::string& line, uint64_t now);
    void log_events(uint64_t now);
    void sample_history(uint64_t now);
    void manage_satellite_output(uint64_t now);
    bool gsv_received_since(uint64_t since) const;
    void notify(std::string text, bool problem);
    void log_memory() const;
    void note_clock(const std::string& line, int64_t realtime_us);
    void log_summary(const char* what, uint64_t now);
    void log_power_state() const;
    void begin_source(uint64_t now);
    void end_source();
    void switch_source(uint64_t now);
    void check_meshtastic_radio(uint64_t now);
    void record_track(uint64_t now);
    void fail_track(std::string path, const std::string& error);
    std::string start_kind() const;

    std::unique_ptr<platform::GnssSource> source_;
    std::unique_ptr<platform::GnssSourceConfig> pending_source_;
    uint64_t pending_source_ms_{0};
    int auto_baud_{0};
    model::NmeaParser parser_;
    platform::GnssSourceStatus source_status_;
    std::deque<RawLine> raw_lines_;
    std::vector<SentenceCounter> counters_;
    bool raw_paused_{false};
    uint64_t start_ms_{0};
    // Journal events: state transitions and a periodic summary.
    DataState logged_data_state_{DataState::NoData};
    bool logged_first_data_{false};
    bool logged_first_fix_{false};
    bool logged_has_fix_{false};
    bool logged_no_gsv_{false};
    int logged_power_lost_{0};
    bool auto_satellite_output_{true};
    model::SatelliteOutputPolicy sat_policy_;
    uint32_t notice_serial_{0};
    std::string notice_text_;
    bool notice_problem_{false};
    int radio_pid_{0};
    uint64_t last_radio_check_ms_{0};
    uint64_t last_fix_log_ms_{0};
    uint64_t last_summary_ms_{0};
    uint64_t summary_sentences_{0};
    std::vector<platform::ReceivedLine> scratch_;
    std::deque<HistorySample> history_;
    uint64_t last_sample_ms_{0};
    uint64_t history_taken_{0};
    model::TripTracker trip_;
    model::TrackSketch sketch_;
    uint64_t trip_fixes_seen_{0};
    model::CourseFilter course_;
    model::GpxFile gpx_;
    model::NmeaLogFile nmea_log_;
    bool record_nmea_{false};
    model::TrackPolicy track_policy_;
    uint64_t last_track_flush_ms_{0};
    std::deque<double> clock_offsets_;
    double clock_offset_min_s_{std::numeric_limits<double>::quiet_NaN()};
    double clock_offset_last_s_{std::numeric_limits<double>::quiet_NaN()};
    reactive::IntSubject revision_{0};
    lv_timer_t* timer_{nullptr};
    uint64_t last_publish_ms_{0};
    uint64_t rate_window_start_ms_{0};
    uint64_t rate_window_sentences_{0};
    uint64_t rate_window_fixes_{0};
    double sentence_rate_{0.0};
    double fix_rate_{0.0};
};

}  // namespace viewmodel
