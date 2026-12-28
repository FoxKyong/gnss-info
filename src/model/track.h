/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * GPX track recording: which fix epochs become track points (TrackPolicy),
 * how a point is written (gpx_track_point) and the file itself (GpxFile).
 * The file is valid GPX after every flush: the closing tags always follow
 * the last point written, so a power loss costs only the unflushed points.
 * NmeaLogFile keeps the received sentences of the same recording, unchanged,
 * for replaying the walk in the simulator (GNSS_INFO_REPLAY).
 */

#pragma once

#include "gnss_state.h"

#include <cstdint>
#include <string>

namespace model {

class TrackPolicy {
public:
    static constexpr double kMovingKmh = 2.0;              // same as the Trip page
    static constexpr double kMaxHdop = 10.0;               // same as the Trip page
    static constexpr uint64_t kStandingIntervalMs = 30000;  // one point per 30 s when standing
    static constexpr uint64_t kGapMs = 5000;                // no usable fix for longer: new segment

    enum class Action {
        Skip,             // not usable, or standing and the last point is recent
        Point,            // write a point
        NewSegmentPoint,  // close the segment (gap), then write a point
    };

    // Call once per fix epoch (when stats.fixes grows).
    Action step(const GnssState& state, uint64_t now_ms);
    void reset() { *this = TrackPolicy{}; }

    static bool usable(const GnssState& state);

private:
    bool any_point_{false};
    uint64_t last_usable_ms_{0};
    uint64_t last_point_ms_{0};
};

// "<trkpt lat=.. lon=..><ele/><time/><fix/><sat/><hdop/><vdop/><pdop/></trkpt>\n",
// with only the elements that are known.
std::string gpx_track_point(const GnssState& state);

class GpxFile {
public:
    GpxFile() = default;
    ~GpxFile();
    GpxFile(const GpxFile&) = delete;
    GpxFile& operator=(const GpxFile&) = delete;

    // Creates the file (never overwrites; mode 0600) with an empty track.
    bool open(const std::string& path, const std::string& name, std::string& error);
    void add_point(const std::string& point_xml);
    void new_segment();
    // Writes the pending points before the closing tags and syncs to disk.
    bool flush(std::string& error);
    bool close(std::string& error);

    bool is_open() const { return fd_ >= 0; }
    const std::string& path() const { return path_; }
    uint64_t points() const { return points_; }
    uint64_t segments() const { return segments_; }
    uint64_t bytes() const;  // file size once the pending points are flushed

private:
    int fd_{-1};
    std::string path_;
    std::string pending_;
    long long end_{0};  // file offset where the closing tags start
    uint64_t points_{0};
    uint64_t segments_{0};
    bool segment_has_points_{false};
};

// Plain text file of received lines, each ended with CR LF as on the wire.
class NmeaLogFile {
public:
    NmeaLogFile() = default;
    ~NmeaLogFile();
    NmeaLogFile(const NmeaLogFile&) = delete;
    NmeaLogFile& operator=(const NmeaLogFile&) = delete;

    // Creates the file (never overwrites; mode 0600).
    bool open(const std::string& path, std::string& error);
    void add_line(const std::string& line);
    // Appends the pending lines and syncs to disk.
    bool flush(std::string& error);
    bool close(std::string& error);

    bool is_open() const { return fd_ >= 0; }
    const std::string& path() const { return path_; }
    uint64_t lines() const { return lines_; }
    uint64_t bytes() const { return written_ + pending_.size(); }

private:
    int fd_{-1};
    std::string path_;
    std::string pending_;
    uint64_t written_{0};
    uint64_t lines_{0};
};

}  // namespace model
