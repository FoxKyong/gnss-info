// SPDX-License-Identifier: GPL-3.0-or-later
// GPX track recording: TrackPolicy, gpx_track_point, GpxFile and NmeaLogFile.

#include "track.h"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>

#include <sys/stat.h>
#include <unistd.h>

namespace {

int checks = 0;
int failures = 0;

#define CHECK(cond)                                                                \
    do {                                                                           \
        ++checks;                                                                  \
        if (!(cond)) {                                                             \
            ++failures;                                                            \
            std::fprintf(stderr, "%s:%d: CHECK(%s)\n", __FILE__, __LINE__, #cond); \
        }                                                                          \
    } while (0)

using model::GnssState;
using model::GpxFile;
using model::NmeaLogFile;
using model::TrackPolicy;
using Action = TrackPolicy::Action;

GnssState fix_state(double speed_kmh) {
    GnssState s;
    s.position_valid = true;
    s.quality = model::FixQuality::Gps;
    s.fix_mode = 3;
    s.latitude = 50.1234567;
    s.longitude = 14.7654321;
    s.altitude_msl = 250.25;
    s.speed_kmh = speed_kmh;
    s.hdop = 0.8;
    s.vdop = 1.2;
    s.pdop = 1.4;
    s.sats_used_gga = 12;
    s.date_valid = s.time_valid = true;
    s.year = 2026;
    s.month = 12;
    s.day = 18;
    s.hour = 9;
    s.minute = 30;
    s.second = 15.0;
    return s;
}

bool contains(const std::string& text, const std::string& part) {
    return text.find(part) != std::string::npos;
}

size_t count(const std::string& text, const std::string& part) {
    size_t n = 0;
    for (size_t pos = text.find(part); pos != std::string::npos; pos = text.find(part, pos + 1)) {
        ++n;
    }
    return n;
}

std::string read_file(const std::string& path) {
    std::ifstream in(path);
    std::stringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

void test_policy_usable() {
    TrackPolicy p;
    GnssState none;
    CHECK(p.step(none, 1000) == Action::Skip);
    GnssState est = fix_state(5.0);
    est.quality = model::FixQuality::Estimated;
    CHECK(p.step(est, 2000) == Action::Skip);
    GnssState poor = fix_state(5.0);
    poor.hdop = 12.0;
    CHECK(p.step(poor, 3000) == Action::Skip);
    GnssState unknown_hdop = fix_state(5.0);
    unknown_hdop.hdop = model::kNaN;
    CHECK(p.step(unknown_hdop, 4000) == Action::Point);
}

void test_policy_moving_and_standing() {
    TrackPolicy p;
    // First usable epoch is always written, even when standing.
    CHECK(p.step(fix_state(0.0), 1000) == Action::Point);
    // Standing, one epoch per second: next point only after 30 s.
    int written = 0;
    for (uint64_t t = 2000; t <= 30000; t += 1000) {
        written += p.step(fix_state(t % 2000 ? 1.9 : 0.5), t) != Action::Skip;
    }
    CHECK(written == 0);
    CHECK(p.step(fix_state(0.0), 31000) == Action::Point);
    // Moving: every epoch.
    CHECK(p.step(fix_state(2.0), 32000) == Action::Point);
    CHECK(p.step(fix_state(5.0), 33000) == Action::Point);
    // Unknown speed counts as standing.
    CHECK(p.step(fix_state(model::kNaN), 34000) == Action::Skip);
}

void test_policy_gap() {
    TrackPolicy p;
    CHECK(p.step(fix_state(5.0), 1000) == Action::Point);
    GnssState lost;
    CHECK(p.step(lost, 2000) == Action::Skip);
    CHECK(p.step(fix_state(5.0), 6000) == Action::Point);  // 5 s since the last usable: no gap yet
    CHECK(p.step(fix_state(0.0), 11001) == Action::NewSegmentPoint);  // > 5 s: new segment, even standing
    CHECK(p.step(fix_state(0.0), 12000) == Action::Skip);

    TrackPolicy first;  // a long wait before the first fix is not a gap
    CHECK(first.step(lost, 1000) == Action::Skip);
    CHECK(first.step(fix_state(0.0), 60000) == Action::Point);

    p.reset();
    CHECK(p.step(fix_state(0.0), 100000) == Action::Point);
}

void test_point_xml() {
    const std::string full = model::gpx_track_point(fix_state(5.0));
    CHECK(full ==
          "<trkpt lat=\"50.1234567\" lon=\"14.7654321\"><ele>250.2</ele><time>2026-12-18T09:30:15Z</time>"
          "<fix>3d</fix><sat>12</sat><hdop>0.8</hdop><vdop>1.2</vdop><pdop>1.4</pdop></trkpt>\n" ||
          full ==
          "<trkpt lat=\"50.1234567\" lon=\"14.7654321\"><ele>250.3</ele><time>2026-12-18T09:30:15Z</time>"
          "<fix>3d</fix><sat>12</sat><hdop>0.8</hdop><vdop>1.2</vdop><pdop>1.4</pdop></trkpt>\n");

    GnssState s = fix_state(5.0);
    s.fix_mode = 2;  // 2D: altitude is stale, left out
    s.second = 7.5;
    s.vdop = s.pdop = model::kNaN;
    const std::string two_d = model::gpx_track_point(s);
    CHECK(!contains(two_d, "<ele>"));
    CHECK(contains(two_d, "<time>2026-12-18T09:30:07.50Z</time>"));
    CHECK(contains(two_d, "<fix>2d</fix>"));
    CHECK(!contains(two_d, "<vdop>"));

    s = fix_state(5.0);
    s.second = 59.999;  // never rounds into the next minute
    CHECK(contains(model::gpx_track_point(s), "T09:30:59.99Z"));

    s = fix_state(5.0);
    s.fix_mode = 1;  // no GSA (receiver sends RMC and GGA only)
    s.date_valid = false;
    s.sats_used_gga = 0;
    s.latitude = -33.5;
    s.longitude = -70.25;
    const std::string bare = model::gpx_track_point(s);
    CHECK(contains(bare, "lat=\"-33.5000000\" lon=\"-70.2500000\""));
    CHECK(contains(bare, "<ele>250."));
    CHECK(!contains(bare, "<time>"));
    CHECK(!contains(bare, "<fix>"));
    CHECK(!contains(bare, "<sat>"));
}

void test_file(const std::string& dir) {
    const std::string path = dir + "/a.gpx";
    std::string error;
    GpxFile gpx;
    CHECK(gpx.open(path, "GNSS Info <test> & more", error));
    CHECK(gpx.is_open());

    struct stat st {};
    CHECK(::stat(path.c_str(), &st) == 0 && (st.st_mode & 0777) == 0600);

    // Valid right after open: empty segment and the closing tags.
    std::string text = read_file(path);
    CHECK(contains(text, "<name>GNSS Info &lt;test&gt; &amp; more</name>"));
    CHECK(text.size() > 23 && text.compare(text.size() - 23, 23, "</trkseg></trk>\n</gpx>\n") == 0);

    gpx.new_segment();  // nothing written yet: no empty segment
    CHECK(gpx.segments() == 1);

    gpx.add_point(model::gpx_track_point(fix_state(5.0)));
    gpx.add_point(model::gpx_track_point(fix_state(5.0)));
    CHECK(count(read_file(path), "<trkpt") == 0);  // pending until flush
    CHECK(gpx.flush(error));
    text = read_file(path);
    CHECK(count(text, "<trkpt") == 2);
    CHECK(count(text, "</gpx>") == 1);
    CHECK(text.compare(text.size() - 23, 23, "</trkseg></trk>\n</gpx>\n") == 0);

    gpx.new_segment();
    gpx.add_point(model::gpx_track_point(fix_state(5.0)));
    CHECK(gpx.segments() == 2);
    CHECK(gpx.points() == 3);
    CHECK(gpx.close(error));
    CHECK(!gpx.is_open());
    text = read_file(path);
    CHECK(count(text, "<trkpt") == 3);
    CHECK(count(text, "<trkseg>") == 2);
    CHECK(count(text, "</trkseg>") == 2);
    CHECK(count(text, "</gpx>") == 1);
    CHECK(gpx.bytes() == text.size());

    // Never overwrites.
    GpxFile again;
    CHECK(!again.open(path, "x", error));
    CHECK(contains(error, "File exists"));
    CHECK(count(read_file(path), "<trkpt") == 3);
    ::unlink(path.c_str());
}

void test_nmea_log(const std::string& dir) {
    const std::string path = dir + "/a.nmea";
    std::string error;
    NmeaLogFile log;
    CHECK(!log.is_open());
    log.add_line("$GNRMC,ignored");  // not open: dropped
    CHECK(log.lines() == 0);
    CHECK(log.open(path, error));

    struct stat st {};
    CHECK(::stat(path.c_str(), &st) == 0 && (st.st_mode & 0777) == 0600 && st.st_size == 0);

    log.add_line("$GNRMC,1*00");
    log.add_line("$GNGGA,2*00");
    CHECK(read_file(path).empty());  // pending until flush
    CHECK(log.bytes() == 26);
    CHECK(log.flush(error));
    CHECK(read_file(path) == "$GNRMC,1*00\r\n$GNGGA,2*00\r\n");
    CHECK(log.flush(error));  // nothing pending: no change
    log.add_line("garbage");  // kept as received
    CHECK(log.close(error));
    CHECK(!log.is_open());
    const std::string text = read_file(path);
    CHECK(text == "$GNRMC,1*00\r\n$GNGGA,2*00\r\ngarbage\r\n");
    CHECK(log.lines() == 3);
    CHECK(log.bytes() == text.size());

    NmeaLogFile again;
    CHECK(!again.open(path, error));
    CHECK(contains(error, "File exists"));
    CHECK(read_file(path) == text);
    ::unlink(path.c_str());
}

}  // namespace

int main() {
    char dir_template[] = "/tmp/gnss-info-track-test-XXXXXX";
    const char* dir = ::mkdtemp(dir_template);
    if (!dir) {
        std::perror("mkdtemp");
        return 1;
    }
    test_policy_usable();
    test_policy_moving_and_standing();
    test_policy_gap();
    test_point_xml();
    test_file(dir);
    test_nmea_log(dir);
    ::rmdir(dir);
    std::printf("track: %d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
