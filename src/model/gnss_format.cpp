/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "gnss_format.h"

#include <cmath>
#include <cstdio>

namespace model {
namespace {

std::string format_coordinate(double degrees, CoordinateFormat format, char positive, char negative,
                              int degree_digits) {
    if (std::isnan(degrees)) {
        return kUnknown;
    }
    const char hemisphere = degrees >= 0 ? positive : negative;
    double value = std::fabs(degrees);
    char buffer[40];
    switch (format) {
        case CoordinateFormat::Decimal:
            std::snprintf(buffer, sizeof(buffer), "%.6f°%c", value, hemisphere);
            break;
        case CoordinateFormat::Ddm: {
            int d = static_cast<int>(value);
            double m = (value - d) * 60.0;
            if (m >= 59.99995) {  // avoid 60.0000 after rounding
                m = 0.0;
                ++d;
            }
            std::snprintf(buffer, sizeof(buffer), "%0*d°%07.4f'%c", degree_digits, d, m, hemisphere);
            break;
        }
        case CoordinateFormat::Dms: {
            int d = static_cast<int>(value);
            const double minutes = (value - d) * 60.0;
            int m = static_cast<int>(minutes);
            double s = (minutes - m) * 60.0;
            if (s >= 59.995) {
                s = 0.0;
                if (++m == 60) {
                    m = 0;
                    ++d;
                }
            }
            std::snprintf(buffer, sizeof(buffer), "%0*d°%02d'%05.2f\"%c", degree_digits, d, m, s,
                          hemisphere);
            break;
        }
    }
    return buffer;
}

}  // namespace

std::string format_latitude(double degrees, CoordinateFormat format) {
    return format_coordinate(degrees, format, 'N', 'S', 2);
}

std::string format_longitude(double degrees, CoordinateFormat format) {
    return format_coordinate(degrees, format, 'E', 'W', 3);
}

const char* coordinate_format_name(CoordinateFormat format) {
    switch (format) {
        case CoordinateFormat::Decimal: return "DEG";
        case CoordinateFormat::Dms: return "DMS";
        case CoordinateFormat::Ddm: return "DDM";
    }
    return "?";
}

const char* cardinal_16(double degrees) {
    static const char* const kNames[16] = {"N",  "NNE", "NE", "ENE", "E",  "ESE", "SE", "SSE",
                                           "S",  "SSW", "SW", "WSW", "W",  "WNW", "NW", "NNW"};
    if (std::isnan(degrees)) {
        return kUnknown;
    }
    double d = std::fmod(degrees, 360.0);
    if (d < 0) {
        d += 360.0;
    }
    return kNames[static_cast<int>(std::floor(d / 22.5 + 0.5)) % 16];
}

std::string format_number(double value, int decimals, const char* unit) {
    if (std::isnan(value)) {
        return kUnknown;
    }
    char buffer[32];
    std::snprintf(buffer, sizeof(buffer), "%.*f%s", decimals, value, unit ? unit : "");
    return buffer;
}

std::string format_hms(int hour, int minute, double second) {
    char buffer[16];
    std::snprintf(buffer, sizeof(buffer), "%02d:%02d:%02d", hour, minute, static_cast<int>(second));
    return buffer;
}

std::string format_duration_ms(unsigned long long ms) {
    const unsigned long long total = ms / 1000ULL;
    const unsigned long long h = total / 3600ULL;
    const unsigned long long m = (total / 60ULL) % 60ULL;
    const unsigned long long s = total % 60ULL;
    char buffer[32];
    if (h > 0) {
        std::snprintf(buffer, sizeof(buffer), "%lluh %02llum", h, m);
    }
    else if (m > 0) {
        std::snprintf(buffer, sizeof(buffer), "%llum %02llus", m, s);
    }
    else {
        std::snprintf(buffer, sizeof(buffer), "%llus", s);
    }
    return buffer;
}

std::string maidenhead(double latitude, double longitude, int characters) {
    if (std::isnan(latitude) || std::isnan(longitude)) {
        return kUnknown;
    }
    double lon = longitude + 180.0;
    double lat = latitude + 90.0;
    lon = std::fmin(std::fmax(lon, 0.0), 359.999999);
    lat = std::fmin(std::fmax(lat, 0.0), 179.999999);
    std::string out;
    out += static_cast<char>('A' + static_cast<int>(lon / 20.0));
    out += static_cast<char>('A' + static_cast<int>(lat / 10.0));
    lon = std::fmod(lon, 20.0);
    lat = std::fmod(lat, 10.0);
    out += static_cast<char>('0' + static_cast<int>(lon / 2.0));
    out += static_cast<char>('0' + static_cast<int>(lat / 1.0));
    lon = std::fmod(lon, 2.0);
    lat = std::fmod(lat, 1.0);
    out += static_cast<char>('a' + static_cast<int>(lon / (2.0 / 24.0)));
    out += static_cast<char>('a' + static_cast<int>(lat / (1.0 / 24.0)));
    if (characters >= 8) {
        lon = std::fmod(lon, 2.0 / 24.0);
        lat = std::fmod(lat, 1.0 / 24.0);
        out += static_cast<char>('0' + static_cast<int>(lon / (2.0 / 240.0)));
        out += static_cast<char>('0' + static_cast<int>(lat / (1.0 / 240.0)));
    }
    return out;
}

}  // namespace model
