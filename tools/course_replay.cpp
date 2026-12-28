// SPDX-License-Identifier: GPL-3.0-or-later
//
// Runs a recorded NMEA file (Settings > Track files: GPX + NMEA) through the
// parser and the CourseFilter, the same way the app does, and compares the
// receiver's course with the smoothed one:
//
//   gnss-info_course_replay walk.nmea          summary
//   gnss-info_course_replay --csv walk.nmea    one line per epoch
//
// The CSV has time, speed and both courses, never the position.

#include "course_filter.h"
#include "gnss_geo.h"
#include "nmea_parser.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

namespace {

bool is_rmc(const std::string& line) {
    return line.size() > 6 && line[0] == '$' && line.compare(3, 3, "RMC") == 0;
}

// Smallest difference between two directions, 0..180.
double angle_diff(double a, double b) {
    const double d = std::fabs(std::fmod(a - b + 540.0, 360.0) - 180.0);
    return d;
}

struct Jumps {
    std::vector<double> values;
    double previous{model::kNaN};

    void add(double course) {
        if (!std::isnan(previous) && !std::isnan(course)) {
            values.push_back(angle_diff(course, previous));
        }
        previous = course;
    }
    void interrupt() { previous = model::kNaN; }
    double mean() const {
        double sum = 0.0;
        for (double v : values) sum += v;
        return values.empty() ? model::kNaN : sum / static_cast<double>(values.size());
    }
    double percentile(double p) const {
        if (values.empty()) return model::kNaN;
        std::vector<double> sorted = values;
        std::sort(sorted.begin(), sorted.end());
        const size_t index = std::min(sorted.size() - 1, static_cast<size_t>(p * static_cast<double>(sorted.size())));
        return sorted[index];
    }
};

}  // namespace

int main(int argc, char** argv) {
    bool csv = false;
    const char* path = nullptr;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--csv") == 0) {
            csv = true;
        }
        else if (!path) {
            path = argv[i];
        }
        else {
            path = nullptr;
            break;
        }
    }
    if (!path) {
        std::fprintf(stderr, "usage: %s [--csv] FILE.nmea\n", argv[0]);
        return 2;
    }
    std::ifstream in(path);
    if (!in) {
        std::perror(path);
        return 1;
    }

    model::NmeaParser parser;
    model::CourseFilter filter;
    uint64_t fixes_seen = 0;
    uint64_t now = 0;          // parser clock: +1 s per RMC, as GNSS_INFO_REPLAY
    uint64_t epoch_ms = 0;     // GNSS time of the current epoch when known
    int64_t first_gnss_ms = -1;
    uint64_t last_moving_ms = 0;
    size_t epochs = 0, fix_epochs = 0, moving_epochs = 0;
    double sum_error = 0.0;
    Jumps raw_jumps, filtered_jumps;

    if (csv) {
        std::printf("utc,speed_kmh,receiver_deg,smoothed_deg\n");
    }

    auto finish_epoch = [&] {
        const auto& s = parser.state();
        if (s.stats.fixes == fixes_seen) {
            return;  // no fix in this epoch
        }
        fixes_seen = s.stats.fixes;
        ++fix_epochs;
        filter.update(s, epoch_ms);
        const double smoothed = filter.course_deg();
        if (csv) {
            std::printf("%02d:%02d:%04.1f,%.2f,", s.hour, s.minute, s.second, s.speed_kmh);
            if (!std::isnan(s.course_deg)) std::printf("%.1f", s.course_deg);
            std::printf(",");
            if (!std::isnan(smoothed)) std::printf("%.1f", smoothed);
            std::printf("\n");
        }
        if (!filter.valid() || std::isnan(s.course_deg)) {
            raw_jumps.interrupt();
            filtered_jumps.interrupt();
            return;
        }
        // Only consecutive seconds count as a jump.
        if (last_moving_ms == 0 || epoch_ms - last_moving_ms > 1500) {
            raw_jumps.interrupt();
            filtered_jumps.interrupt();
        }
        last_moving_ms = epoch_ms;
        ++moving_epochs;
        raw_jumps.add(s.course_deg);
        filtered_jumps.add(smoothed);
        sum_error += angle_diff(s.course_deg, smoothed);
    };

    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        if (line.empty() || line[0] == '#') {
            continue;
        }
        const bool rmc = is_rmc(line);
        if (rmc) {
            if (epochs > 0) {
                finish_epoch();
            }
            ++epochs;
            now += 1000;
        }
        parser.feed(line, now);
        if (rmc) {
            const auto& s = parser.state();
            if (s.time_valid && s.date_valid) {
                const int64_t gnss_ms =
                    model::days_from_civil(s.year, s.month, s.day) * 86400000LL +
                    static_cast<int64_t>(std::llround((s.hour * 3600.0 + s.minute * 60.0 + s.second) * 1000.0));
                if (first_gnss_ms < 0) {
                    first_gnss_ms = gnss_ms - static_cast<int64_t>(now);
                }
                epoch_ms = static_cast<uint64_t>(std::max<int64_t>(0, gnss_ms - first_gnss_ms));
            }
            else {
                epoch_ms = now;
            }
        }
    }
    if (epochs > 0) {
        finish_epoch();
    }

    if (csv) {
        return 0;
    }
    std::printf("%s\n", path);
    std::printf("epochs %zu, with fix %zu, course shown %zu (%.0f %% of fixes)\n", epochs, fix_epochs,
                moving_epochs, fix_epochs ? 100.0 * static_cast<double>(moving_epochs) / static_cast<double>(fix_epochs) : 0.0);
    if (moving_epochs == 0) {
        std::printf("never moving faster than %.1f km/h: nothing to compare\n", model::CourseFilter::kShowKmh);
        return 0;
    }
    std::printf("change per second   receiver  mean %5.1f°  95 %% %5.1f°  max %5.1f°\n", raw_jumps.mean(),
                raw_jumps.percentile(0.95), raw_jumps.percentile(1.0));
    std::printf("                    smoothed  mean %5.1f°  95 %% %5.1f°  max %5.1f°\n", filtered_jumps.mean(),
                filtered_jumps.percentile(0.95), filtered_jumps.percentile(1.0));
    std::printf("mean |receiver - smoothed| %.1f°\n", sum_error / static_cast<double>(moving_epochs));
    return 0;
}
