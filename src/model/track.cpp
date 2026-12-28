/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "track.h"

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstring>

#include <fcntl.h>
#include <unistd.h>

namespace model {
namespace {

constexpr const char* kTrailer = "</trkseg></trk>\n</gpx>\n";

std::string xml_escape(const std::string& text) {
    std::string out;
    for (const char c : text) {
        switch (c) {
            case '&': out += "&amp;"; break;
            case '<': out += "&lt;"; break;
            case '>': out += "&gt;"; break;
            case '"': out += "&quot;"; break;
            default: out += c; break;
        }
    }
    return out;
}

bool write_all(int fd, const std::string& data, long long offset) {
    size_t done = 0;
    while (done < data.size()) {
        const ssize_t n = ::pwrite(fd, data.data() + done, data.size() - done,
                                   static_cast<off_t>(offset + static_cast<long long>(done)));
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            return false;
        }
        done += static_cast<size_t>(n);
    }
    return true;
}

std::string errno_text(const char* what) {
    return std::string(what) + ": " + std::strerror(errno);
}

}  // namespace

bool TrackPolicy::usable(const GnssState& s) {
    return s.has_fix() && !std::isnan(s.latitude) && !std::isnan(s.longitude) &&
           (std::isnan(s.hdop) || s.hdop <= kMaxHdop);
}

TrackPolicy::Action TrackPolicy::step(const GnssState& s, uint64_t now_ms) {
    if (!usable(s)) {
        return Action::Skip;
    }
    const bool gap = any_point_ && last_usable_ms_ != 0 && now_ms - last_usable_ms_ > kGapMs;
    last_usable_ms_ = now_ms;

    const bool moving = !std::isnan(s.speed_kmh) && s.speed_kmh >= kMovingKmh;
    if (any_point_ && !gap && !moving && now_ms - last_point_ms_ < kStandingIntervalMs) {
        return Action::Skip;
    }
    last_point_ms_ = now_ms;
    const bool first = !any_point_;
    any_point_ = true;
    return gap && !first ? Action::NewSegmentPoint : Action::Point;
}

std::string gpx_track_point(const GnssState& s) {
    char buf[96];
    std::string out;
    std::snprintf(buf, sizeof(buf), "<trkpt lat=\"%.7f\" lon=\"%.7f\">", s.latitude, s.longitude);
    out += buf;
    // A 2D fix holds the last altitude; leave it out rather than write a stale one.
    if (!std::isnan(s.altitude_msl) && s.fix_mode != 2) {
        std::snprintf(buf, sizeof(buf), "<ele>%.1f</ele>", s.altitude_msl);
        out += buf;
    }
    if (s.date_valid && s.time_valid) {
        // Centiseconds, as NMEA gives them; never round up into the next minute.
        const long total = std::min(std::lround(s.second * 100.0), 5999L);
        const int whole = static_cast<int>(total / 100);
        const int centi = static_cast<int>(total % 100);
        if (centi != 0) {
            std::snprintf(buf, sizeof(buf), "<time>%04d-%02d-%02dT%02d:%02d:%02d.%02dZ</time>", s.year, s.month,
                          s.day, s.hour, s.minute, whole, centi);
        }
        else {
            std::snprintf(buf, sizeof(buf), "<time>%04d-%02d-%02dT%02d:%02d:%02dZ</time>", s.year, s.month, s.day,
                          s.hour, s.minute, whole);
        }
        out += buf;
    }
    if (s.fix_mode == 2 || s.fix_mode == 3) {
        out += s.fix_mode == 3 ? "<fix>3d</fix>" : "<fix>2d</fix>";
    }
    const int used = s.satellites_used();
    if (used > 0) {
        std::snprintf(buf, sizeof(buf), "<sat>%d</sat>", used);
        out += buf;
    }
    const struct {
        const char* name;
        double value;
    } dops[] = {{"hdop", s.hdop}, {"vdop", s.vdop}, {"pdop", s.pdop}};
    for (const auto& dop : dops) {
        if (!std::isnan(dop.value)) {
            std::snprintf(buf, sizeof(buf), "<%s>%.1f</%s>", dop.name, dop.value, dop.name);
            out += buf;
        }
    }
    out += "</trkpt>\n";
    return out;
}

uint64_t GpxFile::bytes() const {
    return static_cast<uint64_t>(end_) + pending_.size() + std::strlen(kTrailer);
}

GpxFile::~GpxFile() {
    std::string ignored;
    close(ignored);
}

bool GpxFile::open(const std::string& path, const std::string& name, std::string& error) {
    std::string ignored;
    close(ignored);
    fd_ = ::open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    if (fd_ < 0) {
        error = errno_text(("create " + path).c_str());
        return false;
    }
    path_ = path;
    const std::string escaped = xml_escape(name);
    const std::string header =
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        "<gpx version=\"1.1\" creator=\"GNSS Info\" xmlns=\"http://www.topografix.com/GPX/1/1\" "
        "xmlns:xsi=\"http://www.w3.org/2001/XMLSchema-instance\" "
        "xsi:schemaLocation=\"http://www.topografix.com/GPX/1/1 http://www.topografix.com/GPX/1/1/gpx.xsd\">\n"
        "<metadata><name>" + escaped + "</name></metadata>\n"
        "<trk><name>" + escaped + "</name><trkseg>\n";
    if (!write_all(fd_, header + kTrailer, 0) || ::fsync(fd_) != 0) {
        error = errno_text("write");
        ::close(fd_);
        fd_ = -1;
        return false;
    }
    end_ = static_cast<long long>(header.size());
    pending_.clear();
    points_ = 0;
    segments_ = 1;
    segment_has_points_ = false;
    return true;
}

void GpxFile::add_point(const std::string& point_xml) {
    if (!is_open()) {
        return;
    }
    pending_ += point_xml;
    ++points_;
    segment_has_points_ = true;
}

void GpxFile::new_segment() {
    if (!is_open() || !segment_has_points_) {
        return;
    }
    pending_ += "</trkseg><trkseg>\n";
    ++segments_;
    segment_has_points_ = false;
}

bool GpxFile::flush(std::string& error) {
    if (!is_open() || pending_.empty()) {
        return true;
    }
    if (!write_all(fd_, pending_ + kTrailer, end_)) {
        error = errno_text("write");
        return false;
    }
    if (::fsync(fd_) != 0) {
        error = errno_text("fsync");
        return false;
    }
    end_ += static_cast<long long>(pending_.size());
    pending_.clear();
    return true;
}

bool GpxFile::close(std::string& error) {
    if (!is_open()) {
        return true;
    }
    const bool ok = flush(error);
    ::close(fd_);
    fd_ = -1;
    return ok;
}

NmeaLogFile::~NmeaLogFile() {
    std::string ignored;
    close(ignored);
}

bool NmeaLogFile::open(const std::string& path, std::string& error) {
    std::string ignored;
    close(ignored);
    fd_ = ::open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    if (fd_ < 0) {
        error = errno_text(("create " + path).c_str());
        return false;
    }
    path_ = path;
    pending_.clear();
    written_ = 0;
    lines_ = 0;
    return true;
}

void NmeaLogFile::add_line(const std::string& line) {
    if (!is_open()) {
        return;
    }
    pending_ += line;
    pending_ += "\r\n";
    ++lines_;
}

bool NmeaLogFile::flush(std::string& error) {
    if (!is_open() || pending_.empty()) {
        return true;
    }
    if (!write_all(fd_, pending_, static_cast<long long>(written_))) {
        error = errno_text("write");
        return false;
    }
    if (::fdatasync(fd_) != 0) {
        error = errno_text("fdatasync");
        return false;
    }
    written_ += pending_.size();
    pending_.clear();
    return true;
}

bool NmeaLogFile::close(std::string& error) {
    if (!is_open()) {
        return true;
    }
    const bool ok = flush(error);
    ::close(fd_);
    fd_ = -1;
    return ok;
}

}  // namespace model
