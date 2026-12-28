/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "nmea_parser.h"

#include <algorithm>
#include <charconv>
#include <cstdlib>
#include <cstring>

namespace model {
namespace {

constexpr double kKnotsToKmh = 1.852;

size_t index_of(GnssSystem system) {
    return static_cast<size_t>(system);
}

bool to_int(std::string_view s, int& out) {
    if (s.empty()) {
        return false;
    }
    const auto* begin = s.data();
    const auto* end = s.data() + s.size();
    auto result = std::from_chars(begin, end, out);
    return result.ec == std::errc{} && result.ptr == end;
}

bool to_double(std::string_view s, double& out) {
    if (s.empty() || s.size() > 31) {
        return false;
    }
    char buffer[32];
    std::memcpy(buffer, s.data(), s.size());
    buffer[s.size()] = '\0';
    char* end = nullptr;
    out = std::strtod(buffer, &end);
    return end == buffer + s.size();
}

double double_or_nan(std::string_view s) {
    double value;
    return to_double(s, value) ? value : kNaN;
}

std::string_view field(const std::vector<std::string_view>& f, size_t i) {
    return i < f.size() ? f[i] : std::string_view{};
}

int hex_value(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

std::string_view trim_line(std::string_view line) {
    while (!line.empty() && (line.back() == '\r' || line.back() == '\n' || line.back() == ' ' ||
                             line.back() == '\0')) {
        line.remove_suffix(1);
    }
    // Serial noise may precede '$'; resync on the last '$' marker.
    const auto dollar = line.rfind('$');
    if (dollar != std::string_view::npos) {
        line.remove_prefix(dollar);
    }
    return line;
}

}  // namespace

// ---------------------------------------------------------------- statics

bool NmeaParser::verify_checksum(std::string_view line, bool& has_checksum) {
    has_checksum = false;
    if (line.empty() || line.front() != '$') {
        return false;
    }
    const auto star = line.rfind('*');
    if (star == std::string_view::npos) {
        return true;  // accepted, flagged by caller
    }
    if (star + 3 != line.size()) {
        return false;
    }
    has_checksum = true;
    uint8_t sum = 0;
    for (size_t i = 1; i < star; ++i) {
        sum ^= static_cast<uint8_t>(line[i]);
    }
    const int hi = hex_value(line[star + 1]);
    const int lo = hex_value(line[star + 2]);
    return hi >= 0 && lo >= 0 && sum == static_cast<uint8_t>((hi << 4) | lo);
}

double NmeaParser::parse_coordinate(std::string_view value, std::string_view hemisphere) {
    double raw;
    if (!to_double(value, raw) || hemisphere.empty()) {
        return kNaN;
    }
    const double degrees = std::floor(raw / 100.0);
    const double minutes = raw - degrees * 100.0;
    double result = degrees + minutes / 60.0;
    if (hemisphere[0] == 'S' || hemisphere[0] == 'W') {
        result = -result;
    }
    return result;
}

GnssSystem NmeaParser::system_from_talker(std::string_view talker, int prn) {
    if (talker == "GP") {
        return (prn >= 33 && prn <= 64) || (prn >= 120 && prn <= 158) ? GnssSystem::Sbas
                                                                         : GnssSystem::Gps;
    }
    if (talker == "GL") return GnssSystem::Glonass;
    if (talker == "GA") return GnssSystem::Galileo;
    if (talker == "GB" || talker == "BD") return GnssSystem::BeiDou;
    if (talker == "GQ" || talker == "QZ") return GnssSystem::Qzss;
    if (talker == "GI") return GnssSystem::NavIC;
    // "GN" or unknown: classic NMEA PRN ranges.
    if (prn >= 1 && prn <= 32) return GnssSystem::Gps;
    if (prn >= 33 && prn <= 64) return GnssSystem::Sbas;
    if (prn >= 65 && prn <= 96) return GnssSystem::Glonass;
    if (prn >= 193 && prn <= 202) return GnssSystem::Qzss;
    if (prn >= 201 && prn <= 263) return GnssSystem::BeiDou;
    if (prn >= 301 && prn <= 336) return GnssSystem::Galileo;
    return GnssSystem::Unknown;
}

GnssSystem NmeaParser::system_from_gsa_id(int system_id) {
    switch (system_id) {
        case 1: return GnssSystem::Gps;
        case 2: return GnssSystem::Glonass;
        case 3: return GnssSystem::Galileo;
        case 4: return GnssSystem::BeiDou;
        case 5: return GnssSystem::Qzss;
        case 6: return GnssSystem::NavIC;
        default: return GnssSystem::Unknown;
    }
}

// ---------------------------------------------------------------- feed

NmeaParser::Result NmeaParser::feed(std::string_view raw_line, uint64_t now_ms) {
    auto& stats = state_.stats;
    stats.bytes += raw_line.size();
    const auto line = trim_line(raw_line);
    if (line.size() < 6 || line.front() != '$') {
        ++stats.malformed;
        return Result::Malformed;
    }

    bool has_checksum = false;
    if (!verify_checksum(line, has_checksum)) {
        ++stats.checksum_errors;
        return Result::ChecksumError;
    }
    if (!has_checksum) {
        ++stats.no_checksum;
    }

    auto body = line.substr(1);
    const auto star = body.rfind('*');
    if (star != std::string_view::npos) {
        body = body.substr(0, star);
    }

    Fields f;
    f.reserve(24);
    size_t start = 0;
    while (true) {
        const auto comma = body.find(',', start);
        if (comma == std::string_view::npos) {
            f.push_back(body.substr(start));
            break;
        }
        f.push_back(body.substr(start, comma - start));
        start = comma + 1;
    }

    const auto address = f[0];
    // Noise (wrong baud rate) can start with '$', too; without a checksum only
    // the address tells it from a sentence.
    const bool plain = std::all_of(address.begin(), address.end(),
                                   [](char c) { return (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'); });
    if (address.size() < 5 || !plain) {
        ++stats.malformed;
        return Result::Malformed;
    }

    Result result = Result::Unsupported;
    if (address[0] == 'P') {
        result = Result::Unsupported;  // proprietary ($PCAS..., $PMTK...)
    }
    else {
        const auto talker = address.substr(0, 2);
        const auto type = address.substr(2);
        if (type == "RMC") result = handle_rmc(f, now_ms);
        else if (type == "GGA") result = handle_gga(f, now_ms);
        else if (type == "GSA") result = handle_gsa(talker, f);
        else if (type == "GSV") result = handle_gsv(talker, f, now_ms);
        else if (type == "VTG") result = handle_vtg(f);
        else if (type == "GLL") result = handle_gll(f, now_ms);
        else if (type == "ZDA") result = handle_zda(f);
        else if (type == "GST") result = handle_gst(f);
        else if (type == "TXT") result = handle_txt(f);
    }

    switch (result) {
        case Result::Ok:
            ++stats.sentences_ok;
            break;
        case Result::Malformed:
            ++stats.malformed;
            break;
        case Result::Unsupported:
            ++stats.unsupported;
            break;
        case Result::ChecksumError:
            ++stats.checksum_errors;
            break;
    }
    if (result == Result::Ok || result == Result::Unsupported) {
        stats.last_sentence.assign(address.data(), address.size());
        stats.last_sentence_ms = now_ms;
        if (stats.first_sentence_ms == 0) {
            stats.first_sentence_ms = now_ms;
        }
        state_.last_update_ms = now_ms;
    }
    return result;
}

void NmeaParser::reset() {
    *this = NmeaParser{};
}

// ---------------------------------------------------------------- helpers

bool NmeaParser::parse_time(std::string_view value) {
    if (value.size() < 6) {
        return false;
    }
    int hh, mm;
    double ss;
    if (!to_int(value.substr(0, 2), hh) || !to_int(value.substr(2, 2), mm) ||
        !to_double(value.substr(4), ss)) {
        return false;
    }
    state_.hour = hh;
    state_.minute = mm;
    state_.second = ss;
    state_.time_valid = true;
    return true;
}

void NmeaParser::note_epoch(std::string_view time_field) {
    if (time_field.empty() || time_field == last_epoch_time_) {
        return;
    }
    last_epoch_time_.assign(time_field.data(), time_field.size());
    ++epoch_;
}

// ---------------------------------------------------------------- sentences

NmeaParser::Result NmeaParser::handle_rmc(const Fields& f, uint64_t now_ms) {
    if (f.size() < 10) {
        return Result::Malformed;
    }
    note_epoch(field(f, 1));
    parse_time(field(f, 1));
    state_.rmc_status = field(f, 2).empty() ? 'V' : field(f, 2)[0];

    if (!field(f, 12).empty()) {
        state_.mode_indicator = field(f, 12)[0];
    }
    const double lat = parse_coordinate(field(f, 3), field(f, 4));
    const double lon = parse_coordinate(field(f, 5), field(f, 6));
    const bool valid = state_.rmc_status == 'A' && !std::isnan(lat) && !std::isnan(lon);
    if (valid) {
        state_.latitude = lat;
        state_.longitude = lon;
        state_.last_fix_ms = now_ms;
        // AT6668 reports status 'A' with mode 'E' while dead-reckoning: not a fix.
        const char mode = state_.mode_indicator;
        if (mode != 'E' && mode != 'N' && mode != 'M' && mode != 'S') {
            ++state_.stats.fixes;
            if (state_.stats.first_fix_ms == 0) {
                state_.stats.first_fix_ms = now_ms;
            }
        }
    }
    if (!gga_seen_) {
        state_.position_valid = valid;
    }

    double knots;
    if (to_double(field(f, 7), knots)) {
        state_.speed_kmh = knots * kKnotsToKmh;
    }
    else if (!valid) {
        state_.speed_kmh = kNaN;
    }
    state_.course_deg = double_or_nan(field(f, 8));

    const auto date = field(f, 9);
    int dd, mo, yy;
    if (date.size() == 6 && to_int(date.substr(0, 2), dd) && to_int(date.substr(2, 2), mo) &&
        to_int(date.substr(4, 2), yy)) {
        state_.day = dd;
        state_.month = mo;
        state_.year = 2000 + yy;
        state_.date_valid = true;
    }

    double variation;
    if (to_double(field(f, 10), variation)) {
        const auto dir = field(f, 11);
        state_.magnetic_variation = (!dir.empty() && dir[0] == 'W') ? -variation : variation;
    }
    if (!field(f, 13).empty()) {
        state_.nav_status = field(f, 13)[0];
    }
    return Result::Ok;
}

NmeaParser::Result NmeaParser::handle_gga(const Fields& f, uint64_t now_ms) {
    if (f.size() < 12) {
        return Result::Malformed;
    }
    gga_seen_ = true;
    note_epoch(field(f, 1));
    parse_time(field(f, 1));

    int quality = 0;
    to_int(field(f, 6), quality);
    state_.quality = static_cast<FixQuality>(std::clamp(quality, 0, 8));

    const double lat = parse_coordinate(field(f, 2), field(f, 3));
    const double lon = parse_coordinate(field(f, 4), field(f, 5));
    const bool valid = quality > 0 && !std::isnan(lat) && !std::isnan(lon);
    state_.position_valid = valid;
    if (valid) {
        state_.latitude = lat;
        state_.longitude = lon;
        state_.last_fix_ms = now_ms;
    }

    int used = 0;
    state_.sats_used_gga = to_int(field(f, 7), used) ? used : 0;
    const double hdop = double_or_nan(field(f, 8));
    if (!std::isnan(hdop)) {
        state_.hdop = hdop;
    }
    double altitude;
    if (to_double(field(f, 9), altitude)) {
        state_.altitude_msl = altitude;
    }
    else if (!valid) {
        state_.altitude_msl = kNaN;
    }
    double separation;
    if (to_double(field(f, 11), separation)) {
        state_.geoid_separation = separation;
    }
    state_.dgps_age_s = double_or_nan(field(f, 13));
    int station;
    state_.dgps_station = to_int(field(f, 14), station) ? station : -1;
    return Result::Ok;
}

NmeaParser::Result NmeaParser::handle_gsa(std::string_view talker, const Fields& f) {
    if (f.size() < 18) {
        return Result::Malformed;
    }
    int mode = 1;
    if (to_int(field(f, 2), mode)) {
        state_.fix_mode = std::clamp(mode, 1, 3);
    }

    // NMEA 4.1 adds a system id after VDOP.
    int system_id = 0;
    const bool has_system_id = f.size() >= 19 && to_int(field(f, 18), system_id);
    std::vector<std::pair<GnssSystem, int>> used;
    for (size_t i = 3; i < 15; ++i) {
        int prn;
        if (!to_int(field(f, i), prn)) {
            continue;
        }
        GnssSystem system = has_system_id ? system_from_gsa_id(system_id)
                                          : system_from_talker(talker, prn);
        if (system == GnssSystem::Gps && ((prn >= 33 && prn <= 64) || prn >= 120)) {
            system = GnssSystem::Sbas;
        }
        used.emplace_back(system, prn);
    }

    // Systems this GSA speaks for; their used sets are replaced once per epoch.
    std::vector<GnssSystem> covered;
    if (has_system_id) {
        covered.push_back(system_from_gsa_id(system_id));
        if (covered.back() == GnssSystem::Gps) {
            covered.push_back(GnssSystem::Sbas);
        }
    }
    else if (talker != "GN") {
        covered.push_back(system_from_talker(talker, 1));
    }
    else {
        for (const auto& [system, prn] : used) {
            if (std::find(covered.begin(), covered.end(), system) == covered.end()) {
                covered.push_back(system);
            }
        }
    }
    for (auto system : covered) {
        const auto idx = index_of(system);
        if (used_epoch_[idx] != epoch_) {
            used_prns_[idx].clear();
            used_epoch_[idx] = epoch_;
        }
    }
    for (const auto& [system, prn] : used) {
        auto& prns = used_prns_[index_of(system)];
        if (std::find(prns.begin(), prns.end(), prn) == prns.end()) {
            prns.push_back(prn);
        }
    }

    const double pdop = double_or_nan(field(f, 15));
    const double hdop = double_or_nan(field(f, 16));
    const double vdop = double_or_nan(field(f, 17));
    if (!std::isnan(pdop)) state_.pdop = pdop;
    if (!std::isnan(hdop)) state_.hdop = hdop;
    if (!std::isnan(vdop)) state_.vdop = vdop;

    apply_used_flags();
    return Result::Ok;
}

NmeaParser::Result NmeaParser::handle_gsv(std::string_view talker, const Fields& f, uint64_t now_ms) {
    if (f.size() < 4) {
        return Result::Malformed;
    }
    int total, number, in_view;
    if (!to_int(field(f, 1), total) || !to_int(field(f, 2), number) ||
        !to_int(field(f, 3), in_view) || total < 1 || number < 1 || number > total) {
        return Result::Malformed;
    }

    // Satellite blocks of 4 fields follow; a trailing single field is the signal id (4.1).
    const size_t payload = f.size() - 4;
    int signal = 0;
    size_t blocks = payload / 4;
    if (payload % 4 == 1) {
        // One hexadecimal digit, e.g. BeiDou B2I = B.
        const int value = f.back().size() == 1 ? hex_value(f.back()[0]) : -1;
        if (value >= 0 && value < static_cast<int>(kMaxSignals)) {
            signal = value;
        }
    }
    else if (payload % 4 != 0) {
        return Result::Malformed;
    }

    // Group key uses the talker's system (GP covers SBAS PRNs too).
    const GnssSystem group_system =
        talker == "GN" ? GnssSystem::Unknown : system_from_talker(talker, 1);
    auto& group = gsv_groups_[index_of(group_system)][signal];
    if (number == 1) {
        group = GsvGroup{};
        group.active = true;
        group.total = total;
    }
    else if (!group.active || number != group.next || total != group.total) {
        group = GsvGroup{};  // lost a part: drop the group
        return Result::Malformed;
    }
    group.next = number + 1;

    for (size_t b = 0; b < blocks; ++b) {
        const size_t base = 4 + b * 4;
        int prn;
        if (!to_int(field(f, base), prn)) {
            continue;
        }
        Satellite sat;
        sat.system = system_from_talker(talker, prn);
        sat.prn = prn;
        int value;
        sat.elevation = to_int(field(f, base + 1), value) ? value : -1;
        sat.azimuth = to_int(field(f, base + 2), value) ? value : -1;
        sat.snr_by_signal[signal] =
            to_int(field(f, base + 3), value) ? static_cast<int16_t>(value) : kSignalNoSnr;
        sat.last_seen_ms = now_ms;
        group.sats.push_back(sat);
    }

    if (number == total) {
        apply_gsv_group(group_system, signal, group, now_ms);
        group.active = false;
    }
    return Result::Ok;
}

void NmeaParser::apply_gsv_group(GnssSystem group_system,
                                 int signal,
                                 GsvGroup& group,
                                 uint64_t now_ms) {
    auto belongs = [group_system](const Satellite& sat) {
        if (group_system == GnssSystem::Gps) {
            return sat.system == GnssSystem::Gps || sat.system == GnssSystem::Sbas;
        }
        if (group_system == GnssSystem::Unknown) {
            return true;  // "GN" GSV reports everything
        }
        return sat.system == group_system;
    };

    system_seen_ms_[index_of(group_system)] = now_ms;

    auto& sats = state_.satellites;
    // Clear this signal for the group's satellites, then refill from the group.
    for (auto& sat : sats) {
        if (belongs(sat)) {
            sat.snr_by_signal[signal] = kSignalAbsent;
        }
    }
    for (const auto& incoming : group.sats) {
        auto it = std::find_if(sats.begin(), sats.end(), [&](const Satellite& s) {
            return s.system == incoming.system && s.prn == incoming.prn;
        });
        if (it == sats.end()) {
            sats.push_back(incoming);
            continue;
        }
        if (incoming.elevation >= 0) it->elevation = incoming.elevation;
        if (incoming.azimuth >= 0) it->azimuth = incoming.azimuth;
        it->snr_by_signal[signal] = incoming.snr_by_signal[signal];
        it->last_seen_ms = now_ms;
    }
    sats.erase(std::remove_if(sats.begin(), sats.end(),
                              [](const Satellite& s) { return !s.has_any_signal(); }),
               sats.end());
    std::sort(sats.begin(), sats.end(), [](const Satellite& a, const Satellite& b) {
        if (a.system != b.system) return a.system < b.system;
        return a.prn < b.prn;
    });
    apply_used_flags();
}

void NmeaParser::apply_used_flags() {
    for (auto& sat : state_.satellites) {
        const auto& prns = used_prns_[index_of(sat.system)];
        sat.used = std::find(prns.begin(), prns.end(), sat.prn) != prns.end();
    }
}

NmeaParser::Result NmeaParser::handle_vtg(const Fields& f) {
    if (f.size() < 9) {
        return Result::Malformed;
    }
    const double course = double_or_nan(field(f, 1));
    if (!std::isnan(course)) {
        state_.course_deg = course;
    }
    const double kmh = double_or_nan(field(f, 7));
    if (!std::isnan(kmh)) {
        state_.speed_kmh = kmh;
    }
    if (!field(f, 9).empty()) {
        state_.mode_indicator = field(f, 9)[0];
    }
    return Result::Ok;
}

NmeaParser::Result NmeaParser::handle_gll(const Fields& f, uint64_t now_ms) {
    if (f.size() < 7) {
        return Result::Malformed;
    }
    parse_time(field(f, 5));
    const bool valid = !field(f, 6).empty() && field(f, 6)[0] == 'A';
    const double lat = parse_coordinate(field(f, 1), field(f, 2));
    const double lon = parse_coordinate(field(f, 3), field(f, 4));
    if (valid && !std::isnan(lat) && !std::isnan(lon)) {
        state_.latitude = lat;
        state_.longitude = lon;
        state_.last_fix_ms = now_ms;
    }
    return Result::Ok;
}

NmeaParser::Result NmeaParser::handle_zda(const Fields& f) {
    if (f.size() < 5) {
        return Result::Malformed;
    }
    state_.zda_seen = true;
    parse_time(field(f, 1));
    int dd, mo, yyyy;
    if (to_int(field(f, 2), dd) && to_int(field(f, 3), mo) && to_int(field(f, 4), yyyy)) {
        state_.day = dd;
        state_.month = mo;
        state_.year = yyyy;
        state_.date_valid = true;
    }
    int zone;
    state_.zda_zone_hours = to_int(field(f, 5), zone) ? zone : 0;
    state_.zda_zone_minutes = to_int(field(f, 6), zone) ? zone : 0;
    return Result::Ok;
}

NmeaParser::Result NmeaParser::handle_gst(const Fields& f) {
    if (f.size() < 9) {
        return Result::Malformed;
    }
    state_.rms_residual = double_or_nan(field(f, 2));
    state_.sigma_lat_m = double_or_nan(field(f, 6));
    state_.sigma_lon_m = double_or_nan(field(f, 7));
    state_.sigma_alt_m = double_or_nan(field(f, 8));
    return Result::Ok;
}

NmeaParser::Result NmeaParser::handle_txt(const Fields& f) {
    if (f.size() < 5) {
        return Result::Malformed;
    }
    std::string text(field(f, 4));
    // Commas inside the text were split; glue them back.
    for (size_t i = 5; i < f.size(); ++i) {
        text += ',';
        text.append(f[i].data(), f[i].size());
    }
    constexpr std::string_view kAntenna = "ANTENNA ";
    if (text.compare(0, kAntenna.size(), kAntenna) == 0) {
        state_.antenna_status = text.substr(kAntenna.size());
        return Result::Ok;
    }
    auto& texts = state_.receiver_texts;
    if (std::find(texts.begin(), texts.end(), text) == texts.end()) {
        texts.push_back(text);
        if (texts.size() > 8) {
            texts.erase(texts.begin());
        }
    }
    return Result::Ok;
}

void NmeaParser::prune(uint64_t now_ms, uint64_t stale_ms) {
    auto& sats = state_.satellites;
    sats.erase(std::remove_if(sats.begin(), sats.end(),
                              [&](const Satellite& s) {
                                  return now_ms > s.last_seen_ms + stale_ms;
                              }),
               sats.end());
}

// ---------------------------------------------------------------- GnssState / Satellite

int Satellite::best_snr() const {
    int best = kSignalAbsent;
    for (auto snr : snr_by_signal) {
        best = std::max<int>(best, snr);
    }
    return best;
}

bool Satellite::has_any_signal() const {
    return std::any_of(snr_by_signal.begin(), snr_by_signal.end(),
                       [](int16_t snr) { return snr != kSignalAbsent; });
}

bool GnssState::has_fix() const {
    return position_valid && quality != FixQuality::Estimated && quality != FixQuality::Manual &&
           quality != FixQuality::Simulation;
}

int GnssState::satellites_in_view() const {
    return static_cast<int>(satellites.size());
}

int GnssState::satellites_used() const {
    const int used = static_cast<int>(
        std::count_if(satellites.begin(), satellites.end(), [](const Satellite& s) { return s.used; }));
    // Dual band receivers may count signals in GGA, not satellites: a Locosys
    // LU23030-V2 said 64 with 40 satellites in GSA and 50 in view.
    const bool several_signals = std::any_of(satellites.begin(), satellites.end(), [](const Satellite& s) {
        return std::count_if(s.snr_by_signal.begin(), s.snr_by_signal.end(),
                             [](int16_t snr) { return snr != kSignalAbsent; }) > 1;
    });
    return used > 0 && several_signals ? used : std::max(used, sats_used_gga);
}

int GnssState::satellites_in_view(GnssSystem system) const {
    return static_cast<int>(std::count_if(satellites.begin(), satellites.end(),
                                          [&](const Satellite& s) { return s.system == system; }));
}

int GnssState::satellites_used(GnssSystem system) const {
    return static_cast<int>(std::count_if(satellites.begin(), satellites.end(), [&](const Satellite& s) {
        return s.system == system && s.used;
    }));
}

int GnssState::satellites_tracked(GnssSystem system) const {
    return static_cast<int>(std::count_if(satellites.begin(), satellites.end(), [&](const Satellite& s) {
        return s.system == system && s.best_snr() > 0;
    }));
}

double GnssState::mean_snr(GnssSystem system, bool used_only) const {
    double sum = 0.0;
    int count = 0;
    for (const auto& s : satellites) {
        if (s.system != system || (used_only && !s.used)) {
            continue;
        }
        const int snr = s.best_snr();
        if (snr > 0) {
            sum += snr;
            ++count;
        }
    }
    return count ? sum / count : kNaN;
}

const char* GnssState::fix_label() const {
    if (!position_valid) {
        return "NO FIX";
    }
    switch (quality) {
        case FixQuality::Dgps: return fix_mode == 2 ? "DGPS 2D" : "DGPS";
        case FixQuality::Rtk: return "RTK";
        case FixQuality::FloatRtk: return "FLOAT";
        case FixQuality::Estimated: return "EST";
        case FixQuality::Manual: return "MANUAL";
        case FixQuality::Simulation: return "SIM";
        default: break;
    }
    return fix_mode == 2 ? "2D" : "3D";
}

const char* system_short_name(GnssSystem system) {
    switch (system) {
        case GnssSystem::Gps: return "GP";
        case GnssSystem::Glonass: return "GL";
        case GnssSystem::Galileo: return "GA";
        case GnssSystem::BeiDou: return "BD";
        case GnssSystem::Qzss: return "QZ";
        case GnssSystem::NavIC: return "IR";
        case GnssSystem::Sbas: return "SB";
        default: return "??";
    }
}

const char* system_name(GnssSystem system) {
    switch (system) {
        case GnssSystem::Gps: return "GPS";
        case GnssSystem::Glonass: return "GLONASS";
        case GnssSystem::Galileo: return "Galileo";
        case GnssSystem::BeiDou: return "BeiDou";
        case GnssSystem::Qzss: return "QZSS";
        case GnssSystem::NavIC: return "NavIC";
        case GnssSystem::Sbas: return "SBAS";
        default: return "Unknown";
    }
}

const char* fix_quality_name(FixQuality quality) {
    switch (quality) {
        case FixQuality::Invalid: return "No fix";
        case FixQuality::Gps: return "GPS (SPS)";
        case FixQuality::Dgps: return "DGPS";
        case FixQuality::Pps: return "PPS";
        case FixQuality::Rtk: return "RTK fixed";
        case FixQuality::FloatRtk: return "RTK float";
        case FixQuality::Estimated: return "Estimated (DR)";
        case FixQuality::Manual: return "Manual";
        case FixQuality::Simulation: return "Simulation";
    }
    return "?";
}

const char* signal_name(GnssSystem system, int signal_id) {
    if (signal_id == 0) {
        return "any";
    }
    static constexpr const char* kGps[] = {nullptr, "L1 C/A", "L1 P", "L1 M", "L2 P", "L2C-M", "L2C-L", "L5-I", "L5-Q"};
    static constexpr const char* kGlonass[] = {nullptr, "G1 C/A", "G1 P", "G2 C/A", "G2 P"};
    static constexpr const char* kGalileo[] = {nullptr, "E5a", "E5b", "E5a+b", "E6-A", "E6-BC", "E1 A", "E1 B/C"};
    // 4 is B1A in NMEA 4.11, a signal for authorised users only; Locosys receivers number B2a so.
    static constexpr const char* kBeiDou[] = {nullptr, "B1I", "B1Q", "B1C", "B2a", "B2a", "B2b",
                                              "B2a+b", "B3I", "B3Q", "B3A", "B2I", "B2Q"};
    static constexpr const char* kQzss[] = {nullptr, "L1 C/A", "L1C-D", "L1C-P", "LIS", "L2C-M",
                                            "L2C-L", "L5-I", "L5-Q", "L6D", "L6E"};
    static constexpr const char* kNavIC[] = {nullptr, "L5 SPS", "S SPS", "L5 RS", "S RS", "L1 SPS"};
    auto pick = [signal_id](const auto& table) -> const char* {
        const int n = static_cast<int>(sizeof(table) / sizeof(table[0]));
        return (signal_id > 0 && signal_id < n) ? table[signal_id] : nullptr;
    };
    switch (system) {
        case GnssSystem::Gps: return pick(kGps);
        case GnssSystem::Glonass: return pick(kGlonass);
        case GnssSystem::Galileo: return pick(kGalileo);
        case GnssSystem::BeiDou: return pick(kBeiDou);
        case GnssSystem::Qzss: return pick(kQzss);
        case GnssSystem::NavIC: return pick(kNavIC);
        case GnssSystem::Sbas: return signal_id == 1 ? "L1" : signal_id == 7 || signal_id == 8 ? "L5" : nullptr;
        case GnssSystem::Unknown: break;
    }
    return nullptr;
}

const char* mode_indicator_name(char mode) {
    switch (mode) {
        case 'A': return "Autonomous";
        case 'D': return "Differential";
        case 'E': return "Estimated (DR)";
        case 'F': return "RTK float";
        case 'M': return "Manual input";
        case 'N': return "No fix";
        case 'P': return "Precise";
        case 'R': return "RTK fixed";
        case 'S': return "Simulator";
        default: return "--";
    }
}

const char* dop_rating(double dop) {
    if (std::isnan(dop) || dop <= 0.0) return "--";
    if (dop < 1.0) return "ideal";
    if (dop <= 2.0) return "excellent";
    if (dop <= 5.0) return "good";
    if (dop <= 10.0) return "moderate";
    if (dop <= 20.0) return "fair";
    return "poor";
}

double horizontal_error_m(const GnssState& s) {
    if (!s.has_fix()) {
        return kNaN;
    }
    if (!std::isnan(s.sigma_lat_m) && !std::isnan(s.sigma_lon_m)) {
        return std::hypot(s.sigma_lat_m, s.sigma_lon_m);
    }
    // Error of one measured distance; reflections from walls can make it much larger.
    double range_error_m = 5.0;
    if (s.quality == FixQuality::Dgps) range_error_m = 3.0;
    if (s.quality == FixQuality::FloatRtk) range_error_m = 0.5;
    if (s.quality == FixQuality::Rtk) range_error_m = 0.05;
    return s.hdop * range_error_m;
}

}  // namespace model
