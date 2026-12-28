/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Minimal self-contained tests for the NMEA parser (no framework needed).
 */

#include "gnss_format.h"
#include "nmea_parser.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <string>

namespace {

int failures = 0;
int checks = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        ++checks;                                                                \
        if (!(cond)) {                                                           \
            ++failures;                                                          \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
        }                                                                        \
    } while (0)

#define CHECK_NEAR(a, b, eps) CHECK(std::fabs((a) - (b)) < (eps))

// Build "$<body>*CS".
std::string nmea(const std::string& body) {
    unsigned sum = 0;
    for (char c : body) {
        sum ^= static_cast<unsigned char>(c);
    }
    char cs[4];
    std::snprintf(cs, sizeof(cs), "%02X", sum & 0xFF);
    return "$" + body + "*" + cs + "\r\n";
}

using model::GnssSystem;
using model::NmeaParser;
using R = NmeaParser::Result;

void test_checksum() {
    bool has = false;
    CHECK(NmeaParser::verify_checksum("$GPTXT,01,01,01,ANTENNA OPEN*25", has) && has);
    CHECK(!NmeaParser::verify_checksum("$GPTXT,01,01,01,ANTENNA OPEN*26", has));
    CHECK(NmeaParser::verify_checksum("$GPTXT,01,01,01,ANTENNA OPEN", has) && !has);

    NmeaParser p;
    CHECK(p.feed("$GPTXT,01,01,01,ANTENNA OPEN*99", 1) == R::ChecksumError);
    CHECK(p.state().stats.checksum_errors == 1);
    CHECK(p.feed("garbage", 1) == R::Malformed);
    CHECK(p.feed("$x\xfe\xf8\x80\x06,1", 1) == R::Malformed);  // noise at a wrong baud rate
    CHECK(p.feed("$GNxyz,1", 1) == R::Malformed);
    CHECK(p.state().stats.first_sentence_ms == 0);
    // Noise before '$' is skipped.
    CHECK(p.feed("\x01\x7f$GPTXT,01,01,01,ANTENNA OPEN*25\r\n", 2) == R::Ok);
    CHECK(p.state().antenna_status == "OPEN");
}

// Real sentences from an AT6668 (Cap LoRa-1262) without a fix.
void test_at6668_no_fix() {
    NmeaParser p;
    CHECK(p.feed("$GNRMC,,V,,,,,,,,,,N,V*37", 10) == R::Ok);
    CHECK(p.feed("$GNVTG,,,,,,,,,N*2E", 10) == R::Ok);
    CHECK(p.feed("$GNGGA,,,,,,0,00,25.5,,,,,,*64", 10) == R::Ok);
    CHECK(p.feed("$GNGSA,A,1,,,,,,,,,,,,,25.5,25.5,25.5,1*01", 10) == R::Ok);
    CHECK(p.feed("$GPGSV,1,1,00,1*64", 10) == R::Ok);
    CHECK(p.feed("$GAGSV,1,1,00,7*73", 10) == R::Ok);
    CHECK(p.feed("$GNZDA,,,,,,*56", 10) == R::Ok);
    CHECK(p.feed("$GNGLL,,,,,,V,N*7A", 10) == R::Ok);
    const auto& s = p.state();
    CHECK(!s.position_valid);
    CHECK(!s.has_fix());
    CHECK(std::string(s.fix_label()) == "NO FIX");
    CHECK(s.fix_mode == 1);
    CHECK_NEAR(s.hdop, 25.5, 1e-9);
    CHECK(s.satellites_in_view() == 0);
    CHECK(s.stats.sentences_ok == 8);
    CHECK(s.stats.checksum_errors == 0);
}

void test_fix_epoch() {
    NmeaParser p;
    CHECK(p.feed(nmea("GNRMC,101530.00,A,5005.21900,N,01425.24600,E,2.700,84.5,101226,,,A,V"), 100) == R::Ok);
    CHECK(p.feed(nmea("GNGGA,101530.00,5005.21900,N,01425.24600,E,1,12,0.8,212.4,M,44.1,M,,"), 100) == R::Ok);
    CHECK(p.feed(nmea("GNGSA,A,3,05,13,15,18,,,,,,,,,1.4,0.8,1.1,1"), 100) == R::Ok);
    CHECK(p.feed(nmea("GNGSA,A,3,11,12,,,,,,,,,,,1.4,0.8,1.1,3"), 100) == R::Ok);
    CHECK(p.feed(nmea("GPGSV,2,1,06,05,45,120,40,13,30,200,35,15,60,300,42,18,10,045,,1"), 100) == R::Ok);
    CHECK(p.feed(nmea("GPGSV,2,2,06,20,05,010,,42,30,150,38,1"), 100) == R::Ok);
    CHECK(p.feed(nmea("GAGSV,1,1,03,11,50,100,44,12,20,250,33,26,70,010,,7"), 100) == R::Ok);
    CHECK(p.feed(nmea("GNZDA,101530.00,10,12,2026,00,00"), 100) == R::Ok);

    const auto& s = p.state();
    CHECK(s.position_valid);
    CHECK(s.has_fix());
    CHECK_NEAR(s.latitude, 50.0 + 5.219 / 60.0, 1e-9);
    CHECK_NEAR(s.longitude, 14.0 + 25.246 / 60.0, 1e-9);
    CHECK_NEAR(s.altitude_msl, 212.4, 1e-9);
    CHECK_NEAR(s.geoid_separation, 44.1, 1e-9);
    CHECK_NEAR(s.speed_kmh, 2.7 * 1.852, 1e-9);
    CHECK_NEAR(s.course_deg, 84.5, 1e-9);
    CHECK(s.year == 2026 && s.month == 12 && s.day == 10);
    CHECK(s.hour == 10 && s.minute == 15 && std::fabs(s.second - 30.0) < 1e-9);
    CHECK(s.fix_mode == 3);
    CHECK(std::string(s.fix_label()) == "3D");
    CHECK_NEAR(s.pdop, 1.4, 1e-9);
    CHECK_NEAR(s.vdop, 1.1, 1e-9);

    // GP talker PRN 42 is SBAS.
    CHECK(s.satellites_in_view(GnssSystem::Gps) == 5);
    CHECK(s.satellites_in_view(GnssSystem::Sbas) == 1);
    CHECK(s.satellites_in_view(GnssSystem::Galileo) == 3);
    CHECK(s.satellites_in_view() == 9);
    CHECK(s.satellites_used(GnssSystem::Gps) == 4);
    CHECK(s.satellites_used(GnssSystem::Galileo) == 2);
    CHECK(s.satellites_used() == 12);  // GGA says 12 > 6 flagged
    CHECK(s.satellites_tracked(GnssSystem::Gps) == 3);
    CHECK_NEAR(s.mean_snr(GnssSystem::Galileo, false), (44 + 33) / 2.0, 1e-9);

    // A second epoch with a smaller GPS used set replaces the first.
    CHECK(p.feed(nmea("GNRMC,101531.00,A,5005.21900,N,01425.24600,E,0.0,,101226,,,A,V"), 1100) == R::Ok);
    CHECK(p.feed(nmea("GNGSA,A,3,05,,,,,,,,,,,,1.9,1.0,1.6,1"), 1100) == R::Ok);
    CHECK(p.state().satellites_used(GnssSystem::Gps) == 1);
    CHECK(std::isnan(p.state().course_deg));

    // GSV with zero satellites clears that system/signal.
    CHECK(p.feed(nmea("GAGSV,1,1,00,7"), 1100) == R::Ok);
    CHECK(p.state().satellites_in_view(GnssSystem::Galileo) == 0);

    // Dead reckoning (AT6668: RMC 'A' + mode 'E', GGA quality 6) is not a fix.
    const auto fixes = p.state().stats.fixes;
    CHECK(p.feed(nmea("GNRMC,101533.00,A,5005.21900,N,01425.24600,E,0.0,,101226,,,E,V"), 1150) == R::Ok);
    CHECK(p.feed(nmea("GNGGA,101533.00,5005.21900,N,01425.24600,E,6,05,25.5,310.5,M,43.0,M,,"), 1150) == R::Ok);
    CHECK(p.state().stats.fixes == fixes);
    CHECK(p.state().position_valid && !p.state().has_fix());
    CHECK(std::string(p.state().fix_label()) == "EST");

    // Losing the fix.
    CHECK(p.feed(nmea("GNGGA,101532.00,,,,,0,00,99.0,,,,,,"), 1200) == R::Ok);
    CHECK(!p.state().position_valid);
}

void test_multi_signal_and_lost_part() {
    NmeaParser p;
    // BeiDou B1I (signal 1) and B1C (signal 3) for the same satellite.
    CHECK(p.feed(nmea("GBGSV,1,1,01,19,40,090,30,1"), 10) == R::Ok);
    CHECK(p.feed(nmea("GBGSV,1,1,01,19,40,090,36,3"), 10) == R::Ok);
    CHECK(p.state().satellites_in_view(GnssSystem::BeiDou) == 1);
    CHECK(p.state().satellites.front().best_snr() == 36);
    // B1C disappears, B1I stays.
    CHECK(p.feed(nmea("GBGSV,1,1,00,3"), 20) == R::Ok);
    CHECK(p.state().satellites.front().best_snr() == 30);

    // Part 2 without part 1 is rejected and does not corrupt the list.
    CHECK(p.feed(nmea("GLGSV,2,2,05,70,10,100,20,1"), 30) == R::Malformed);
    CHECK(p.state().satellites_in_view(GnssSystem::Glonass) == 0);

    // Stale pruning.
    p.prune(20000, 5000);
    CHECK(p.state().satellites_in_view() == 0);
}

void test_legacy_nmea() {
    // NMEA 2.x style: GN talker without system id, PRN ranges decide.
    NmeaParser p;
    CHECK(p.feed(nmea("GNGSA,A,3,05,13,67,68,,,,,,,,,2.0,1.2,1.6"), 10) == R::Ok);
    CHECK(p.feed(nmea("GPGSV,1,1,02,05,45,120,40,13,30,200,35"), 10) == R::Ok);
    CHECK(p.feed(nmea("GLGSV,1,1,02,67,20,100,30,68,50,300,31"), 10) == R::Ok);
    CHECK(p.state().satellites_used(GnssSystem::Gps) == 2);
    CHECK(p.state().satellites_used(GnssSystem::Glonass) == 2);
    CHECK(p.feed(nmea("GPGST,101530.00,1.2,3.0,2.0,45.0,1.5,1.7,2.9"), 10) == R::Ok);
    CHECK_NEAR(p.state().sigma_lat_m, 1.5, 1e-9);
    CHECK_NEAR(p.state().sigma_alt_m, 2.9, 1e-9);
}

// Dual band with NavIC, as from an L1/L5 receiver.
void test_dual_band() {
    NmeaParser p;
    const auto find = [&p](GnssSystem system, int prn) -> const model::Satellite* {
        for (const auto& s : p.state().satellites) {
            if (s.system == system && s.prn == prn) return &s;
        }
        return nullptr;
    };
    CHECK(p.feed(nmea("GPGSV,1,1,02,05,60,120,41,12,35,210,33,1"), 10) == R::Ok);
    CHECK(p.feed(nmea("GPGSV,1,1,01,05,60,120,44,8"), 10) == R::Ok);
    CHECK(p.feed(nmea("GAGSV,1,1,01,03,40,050,38,7"), 10) == R::Ok);
    CHECK(p.feed(nmea("GAGSV,1,1,01,03,40,050,40,1"), 10) == R::Ok);
    CHECK(p.feed(nmea("GBGSV,1,1,01,21,50,080,35,B"), 10) == R::Ok);  // hexadecimal signal id
    CHECK(p.feed(nmea("GIGSV,1,1,02,02,12,110,31,06,20,120,,1"), 10) == R::Ok);
    CHECK(p.state().satellites.size() == 6);  // two bands are still one satellite
    const auto* gps = find(GnssSystem::Gps, 5);
    CHECK(gps && gps->snr_by_signal[1] == 41 && gps->snr_by_signal[8] == 44 && gps->best_snr() == 44);
    const auto* galileo = find(GnssSystem::Galileo, 3);
    CHECK(galileo && galileo->snr_by_signal[7] == 38 && galileo->snr_by_signal[1] == 40);
    const auto* beidou = find(GnssSystem::BeiDou, 21);
    CHECK(beidou && beidou->snr_by_signal[11] == 35);
    CHECK(std::string(model::signal_name(GnssSystem::BeiDou, 11)) == "B2I");
    CHECK(std::string(model::signal_name(GnssSystem::Sbas, 8)) == "L5");
    CHECK(find(GnssSystem::NavIC, 2) && find(GnssSystem::NavIC, 6));
    CHECK(p.feed(nmea("GNGSA,A,3,02,06,,,,,,,,,,,1.2,0.8,0.9,6"), 11) == R::Ok);
    CHECK(p.state().satellites_used(GnssSystem::NavIC) == 2);
    CHECK(p.state().satellites_used() == 2);
    // GGA of a dual band receiver counts signals: 2 GPS satellites on 3 signals, 1 Galileo on 2, 2 NavIC.
    CHECK(p.feed(nmea("GNGSA,A,3,05,12,,,,,,,,,,,1.2,0.8,0.9,1"), 12) == R::Ok);
    CHECK(p.feed(nmea("GNGSA,A,3,03,,,,,,,,,,,,1.2,0.8,0.9,3"), 12) == R::Ok);
    CHECK(p.feed(nmea("GNGGA,101530.00,4800.0000,N,01100.0000,E,1,07,0.8,300.0,M,46.0,M,,"), 12) == R::Ok);
    CHECK(p.state().sats_used_gga == 7);
    CHECK(p.state().satellites_used() == 5);
    CHECK(p.state().satellites_used() <= p.state().satellites_in_view());
    // L5 fades: the satellite stays with L1.
    CHECK(p.feed(nmea("GPGSV,1,1,00,8"), 1000) == R::Ok);
    gps = find(GnssSystem::Gps, 5);
    CHECK(gps && gps->best_snr() == 41);
}

void test_coordinates() {
    CHECK_NEAR(NmeaParser::parse_coordinate("4807.038", "N"), 48.0 + 7.038 / 60.0, 1e-12);
    CHECK_NEAR(NmeaParser::parse_coordinate("01131.000", "W"), -(11.0 + 31.0 / 60.0), 1e-12);
    CHECK(std::isnan(NmeaParser::parse_coordinate("", "N")));
}

void test_names() {
    using model::GnssSystem;
    CHECK(std::string(model::signal_name(GnssSystem::Galileo, 7)) == "E1 B/C");
    CHECK(std::string(model::signal_name(GnssSystem::Gps, 1)) == "L1 C/A");
    CHECK(std::string(model::signal_name(GnssSystem::BeiDou, 11)) == "B2I");
    CHECK(std::string(model::signal_name(GnssSystem::BeiDou, 4)) == "B2a");  // Locosys
    CHECK(std::string(model::signal_name(GnssSystem::BeiDou, 5)) == "B2a");  // NMEA 4.11
    CHECK(std::string(model::signal_name(GnssSystem::Gps, 0)) == "any");
    CHECK(model::signal_name(GnssSystem::Glonass, 9) == nullptr);
    CHECK(model::signal_name(GnssSystem::Unknown, 1) == nullptr);
    CHECK(std::string(model::mode_indicator_name('E')) == "Estimated (DR)");
    CHECK(std::string(model::dop_rating(0.9)) == "ideal");
    CHECK(std::string(model::dop_rating(2.0)) == "excellent");
    CHECK(std::string(model::dop_rating(12.1)) == "fair");
    CHECK(std::string(model::dop_rating(25.0)) == "poor");
    CHECK(std::string(model::dop_rating(model::kNaN)) == "--");
}

void test_format() {
    using model::CoordinateFormat;
    CHECK(model::format_latitude(50.0875, CoordinateFormat::Decimal) == "50.087500\u00B0N");
    CHECK(model::format_longitude(-14.4213, CoordinateFormat::Decimal) == "14.421300\u00B0W");
    CHECK(model::format_latitude(50.0875, CoordinateFormat::Dms) == "50\u00B005'15.00\"N");
    CHECK(model::format_longitude(14.4213, CoordinateFormat::Ddm) == "014\u00B025.2780'E");
    CHECK(model::format_latitude(49.9999999, CoordinateFormat::Dms) == "50\u00B000'00.00\"N");
    CHECK(model::format_latitude(model::kNaN, CoordinateFormat::Dms) == "--");
    CHECK(std::string(model::cardinal_16(0)) == "N");
    CHECK(std::string(model::cardinal_16(107.4)) == "ESE");
    CHECK(std::string(model::cardinal_16(354)) == "N");
    CHECK(std::string(model::cardinal_16(-90)) == "W");
    CHECK(model::format_number(212.44, 1, " m") == "212.4 m");
    CHECK(model::format_duration_ms(3725000) == "1h 02m");
    CHECK(model::format_duration_ms(185000) == "3m 05s");
    CHECK(model::maidenhead(48.14666, 11.60833) == "JN58td");
    CHECK(model::maidenhead(48.14666, 11.60833, 8).substr(0, 6) == "JN58td");
}

// Summarize a recorded NMEA file: gnss-info_tests <file.nmea>
int summarize(const char* path) {
    std::ifstream in(path);
    if (!in) {
        std::fprintf(stderr, "cannot open %s\n", path);
        return 2;
    }
    NmeaParser p;
    std::string line;
    uint64_t t = 0;
    int max_view = 0, max_used = 0;
    while (std::getline(in, line)) {
        if (line.empty() || line[0] == '#') {
            continue;
        }
        if (line.size() > 6 && line.compare(3, 3, "RMC") == 0) {
            t += 1000;
        }
        p.feed(line, t);
        max_view = std::max(max_view, p.state().satellites_in_view());
        max_used = std::max(max_used, p.state().satellites_used());
    }
    const auto& s = p.state();
    std::printf("ok=%llu crc=%llu malformed=%llu unsupported=%llu no_cs=%llu fixes=%llu\n",
                (unsigned long long)s.stats.sentences_ok, (unsigned long long)s.stats.checksum_errors,
                (unsigned long long)s.stats.malformed, (unsigned long long)s.stats.unsupported,
                (unsigned long long)s.stats.no_checksum, (unsigned long long)s.stats.fixes);
    std::printf("last: %s fix=%s quality=%d mode=%d used=%d view=%d (max used %d, max view %d)\n",
                s.stats.last_sentence.c_str(), s.fix_label(), static_cast<int>(s.quality), s.fix_mode,
                s.satellites_used(), s.satellites_in_view(), max_used, max_view);
    std::printf("dop: p=%.1f h=%.1f v=%.1f antenna=%s\n", s.pdop, s.hdop, s.vdop, s.antenna_status.c_str());
    for (size_t i = 0; i < model::kGnssSystemCount; ++i) {
        const auto sys = static_cast<GnssSystem>(i);
        if (s.satellites_in_view(sys)) {
            std::printf("  %-8s view=%2d used=%2d tracked=%2d meanSNR=%.1f\n", model::system_name(sys),
                        s.satellites_in_view(sys), s.satellites_used(sys), s.satellites_tracked(sys),
                        s.mean_snr(sys, false));
        }
    }
    return 0;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc > 1) {
        return summarize(argv[1]);
    }
    test_checksum();
    test_at6668_no_fix();
    test_fix_epoch();
    test_multi_signal_and_lost_part();
    test_legacy_nmea();
    test_coordinates();
    test_format();
    test_names();
    test_dual_band();
    std::printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
