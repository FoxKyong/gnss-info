/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "gnss_geo.h"

#include "gnss_format.h"

#include <cmath>
#include <cstdio>

namespace model {
namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kDeg = kPi / 180.0;
constexpr double kA = 6378137.0;              // WGS84 semi-major axis
constexpr double kF = 1.0 / 298.257223563;    // flattening
constexpr double kB = kA * (1.0 - kF);
constexpr double kK0 = 0.9996;

int utm_zone(double lat, double lon) {
    int zone = static_cast<int>(std::floor((lon + 180.0) / 6.0)) + 1;
    if (zone > 60) zone = 60;  // lon == 180
    // Norway: 32V widened west.
    if (lat >= 56.0 && lat < 64.0 && lon >= 3.0 && lon < 12.0) {
        return 32;
    }
    // Svalbard: 31X, 33X, 35X, 37X widened, 32/34/36X unused.
    if (lat >= 72.0 && lat <= 84.0 && lon >= 0.0 && lon < 42.0) {
        if (lon < 9.0) return 31;
        if (lon < 21.0) return 33;
        if (lon < 33.0) return 35;
        return 37;
    }
    return zone;
}

char lat_band(double lat) {
    static constexpr char kBands[] = "CDEFGHJKLMNPQRSTUVWX";
    if (lat >= 72.0) return 'X';  // X spans 72..84
    const int index = static_cast<int>(std::floor((lat + 80.0) / 8.0));
    return kBands[index < 0 ? 0 : (index > 19 ? 19 : index)];
}

}  // namespace

Utm to_utm(double latitude, double longitude) {
    Utm utm;
    if (std::isnan(latitude) || std::isnan(longitude) || latitude < -80.0 || latitude > 84.0) {
        return utm;
    }
    double lon = std::fmod(longitude + 180.0, 360.0);
    if (lon < 0) lon += 360.0;
    lon -= 180.0;

    utm.zone = utm_zone(latitude, lon);
    utm.band = lat_band(latitude);
    utm.north = latitude >= 0.0;

    // Krüger series to n^4 (Karney 2011), sub-millimetre within a zone.
    const double n = kF / (2.0 - kF);
    const double n2 = n * n, n3 = n2 * n, n4 = n3 * n;
    const double big_a = kA / (1.0 + n) * (1.0 + n2 / 4.0 + n4 / 64.0);
    const double alpha[4] = {n / 2.0 - 2.0 * n2 / 3.0 + 5.0 * n3 / 16.0 + 41.0 * n4 / 180.0,
                             13.0 * n2 / 48.0 - 3.0 * n3 / 5.0 + 557.0 * n4 / 1440.0,
                             61.0 * n3 / 240.0 - 103.0 * n4 / 140.0,
                             49561.0 * n4 / 161280.0};

    const double phi = latitude * kDeg;
    const double lambda = (lon - (utm.zone * 6.0 - 183.0)) * kDeg;
    const double e = std::sqrt(kF * (2.0 - kF));
    const double t = std::sinh(std::atanh(std::sin(phi)) - e * std::atanh(e * std::sin(phi)));
    const double xi = std::atan2(t, std::cos(lambda));
    const double eta = std::atanh(std::sin(lambda) / std::sqrt(1.0 + t * t));

    double x = eta;
    double y = xi;
    for (int j = 1; j <= 4; ++j) {
        x += alpha[j - 1] * std::cos(2.0 * j * xi) * std::sinh(2.0 * j * eta);
        y += alpha[j - 1] * std::sin(2.0 * j * xi) * std::cosh(2.0 * j * eta);
    }
    utm.easting = 500000.0 + kK0 * big_a * x;
    utm.northing = kK0 * big_a * y + (utm.north ? 0.0 : 10000000.0);
    utm.valid = true;
    return utm;
}

std::string format_utm(const Utm& utm) {
    if (!utm.valid) {
        return kUnknown;
    }
    char text[40];
    std::snprintf(text, sizeof(text), "%d%c %06ld %07ld", utm.zone, utm.band,
                  static_cast<long>(std::floor(utm.easting)), static_cast<long>(std::floor(utm.northing)));
    return text;
}

std::string format_mgrs(double latitude, double longitude, int digits) {
    const Utm utm = to_utm(latitude, longitude);
    if (!utm.valid || digits < 1 || digits > 5) {
        return kUnknown;
    }
    // 100 km square: column letter set by zone, row letters cycle every 2000 km
    // and are shifted by 5 in even zones.
    static constexpr const char* kColumns[3] = {"STUVWXYZ", "ABCDEFGH", "JKLMNPQR"};
    static constexpr char kRows[] = "ABCDEFGHJKLMNPQRSTUV";
    const long e = static_cast<long>(std::floor(utm.easting));
    const long nn = static_cast<long>(std::floor(utm.northing));
    const int column = static_cast<int>(e / 100000) - 1;
    if (column < 0 || column > 7) {
        return kUnknown;
    }
    int row = static_cast<int>((nn / 100000) % 20);
    if (utm.zone % 2 == 0) {
        row = (row + 5) % 20;
    }
    long divisor = 1;
    for (int i = digits; i < 5; ++i) divisor *= 10;
    char text[48];
    std::snprintf(text, sizeof(text), "%d%c %c%c %0*ld %0*ld", utm.zone, utm.band, kColumns[utm.zone % 3][column],
                  kRows[row], digits, (e % 100000) / divisor, digits, (nn % 100000) / divisor);
    return text;
}

std::string plus_code(double latitude, double longitude) {
    if (std::isnan(latitude) || std::isnan(longitude)) {
        return kUnknown;
    }
    static constexpr char kAlphabet[] = "23456789CFGHJMPQRVWX";
    // Integer arithmetic as in the reference implementation: 5 pairs (base 20)
    // then 5 grid digits (5 rows x 4 columns), of which one is kept.
    constexpr int64_t kLatMultiplier = 8000LL * 3125LL;  // 20^3 * 5^5
    constexpr int64_t kLngMultiplier = 8000LL * 1024LL;  // 20^3 * 4^5
    constexpr int64_t kLatMax = 180LL * kLatMultiplier;
    constexpr int64_t kLngMax = 360LL * kLngMultiplier;
    int64_t lat = static_cast<int64_t>(std::floor((latitude + 90.0) * kLatMultiplier + 1e-6));
    int64_t lng = static_cast<int64_t>(std::floor((longitude + 180.0) * kLngMultiplier + 1e-6));
    lat = lat < 0 ? 0 : (lat >= kLatMax ? kLatMax - 1 : lat);
    lng = ((lng % kLngMax) + kLngMax) % kLngMax;

    char digits[15];
    for (int i = 0; i < 5; ++i) {  // grid digits, least significant first
        digits[14 - i] = kAlphabet[(lat % 5) * 4 + (lng % 4)];
        lat /= 5;
        lng /= 4;
    }
    for (int i = 0; i < 5; ++i) {  // pairs
        digits[9 - i * 2] = kAlphabet[lng % 20];
        digits[8 - i * 2] = kAlphabet[lat % 20];
        lat /= 20;
        lng /= 20;
    }
    std::string code(digits, digits + 8);
    code += '+';
    code.append(digits + 8, digits + 11);
    return code;
}

std::string geohash(double latitude, double longitude, int characters) {
    if (std::isnan(latitude) || std::isnan(longitude) || characters < 1 || characters > 12) {
        return kUnknown;
    }
    static constexpr char kBase32[] = "0123456789bcdefghjkmnpqrstuvwxyz";
    double lat_lo = -90.0, lat_hi = 90.0, lon_lo = -180.0, lon_hi = 180.0;
    std::string hash;
    bool even = true;  // longitude bit first
    int bits = 0, value = 0;
    while (static_cast<int>(hash.size()) < characters) {
        double& lo = even ? lon_lo : lat_lo;
        double& hi = even ? lon_hi : lat_hi;
        const double v = even ? longitude : latitude;
        const double mid = (lo + hi) / 2.0;
        value <<= 1;
        if (v >= mid) {
            value |= 1;
            lo = mid;
        }
        else {
            hi = mid;
        }
        even = !even;
        if (++bits == 5) {
            hash += kBase32[value];
            bits = 0;
            value = 0;
        }
    }
    return hash;
}

Geodesic geodesic(double lat1, double lon1, double lat2, double lon2) {
    if (std::isnan(lat1) || std::isnan(lon1) || std::isnan(lat2) || std::isnan(lon2)) {
        return {std::nan(""), std::nan("")};
    }
    const double u1 = std::atan((1.0 - kF) * std::tan(lat1 * kDeg));
    const double u2 = std::atan((1.0 - kF) * std::tan(lat2 * kDeg));
    const double l = (lon2 - lon1) * kDeg;
    const double sin_u1 = std::sin(u1), cos_u1 = std::cos(u1);
    const double sin_u2 = std::sin(u2), cos_u2 = std::cos(u2);

    double lambda = l;
    double sin_sigma = 0, cos_sigma = 0, sigma = 0, cos2_alpha = 0, cos_2sm = 0;
    bool converged = false;
    for (int i = 0; i < 200; ++i) {
        const double sin_l = std::sin(lambda), cos_l = std::cos(lambda);
        sin_sigma = std::sqrt(std::pow(cos_u2 * sin_l, 2) + std::pow(cos_u1 * sin_u2 - sin_u1 * cos_u2 * cos_l, 2));
        if (sin_sigma == 0.0) {
            return {0.0, 0.0};  // coincident points
        }
        cos_sigma = sin_u1 * sin_u2 + cos_u1 * cos_u2 * cos_l;
        sigma = std::atan2(sin_sigma, cos_sigma);
        const double sin_alpha = cos_u1 * cos_u2 * sin_l / sin_sigma;
        cos2_alpha = 1.0 - sin_alpha * sin_alpha;
        cos_2sm = cos2_alpha != 0.0 ? cos_sigma - 2.0 * sin_u1 * sin_u2 / cos2_alpha : 0.0;
        const double c = kF / 16.0 * cos2_alpha * (4.0 + kF * (4.0 - 3.0 * cos2_alpha));
        const double previous = lambda;
        lambda = l + (1.0 - c) * kF * sin_alpha *
                         (sigma + c * sin_sigma * (cos_2sm + c * cos_sigma * (-1.0 + 2.0 * cos_2sm * cos_2sm)));
        if (std::fabs(lambda - previous) < 1e-12) {
            converged = true;
            break;
        }
    }
    if (!converged) {
        // Spherical fallback (haversine), only near-antipodal points get here.
        const double p1 = lat1 * kDeg, p2 = lat2 * kDeg;
        const double h = std::pow(std::sin((p2 - p1) / 2), 2) + std::cos(p1) * std::cos(p2) * std::pow(std::sin(l / 2), 2);
        const double d = 2.0 * 6371008.8 * std::asin(std::sqrt(h));
        double b = std::atan2(std::sin(l) * std::cos(p2), std::cos(p1) * std::sin(p2) - std::sin(p1) * std::cos(p2) * std::cos(l)) / kDeg;
        return {d, std::fmod(b + 360.0, 360.0)};
    }
    const double u_sq = cos2_alpha * (kA * kA - kB * kB) / (kB * kB);
    const double big_a = 1.0 + u_sq / 16384.0 * (4096.0 + u_sq * (-768.0 + u_sq * (320.0 - 175.0 * u_sq)));
    const double big_b = u_sq / 1024.0 * (256.0 + u_sq * (-128.0 + u_sq * (74.0 - 47.0 * u_sq)));
    const double delta_sigma =
        big_b * sin_sigma *
        (cos_2sm + big_b / 4.0 *
                       (cos_sigma * (-1.0 + 2.0 * cos_2sm * cos_2sm) -
                        big_b / 6.0 * cos_2sm * (-3.0 + 4.0 * sin_sigma * sin_sigma) * (-3.0 + 4.0 * cos_2sm * cos_2sm)));
    const double distance = kB * big_a * (sigma - delta_sigma);
    const double bearing = std::atan2(cos_u2 * std::sin(lambda), cos_u1 * sin_u2 - sin_u1 * cos_u2 * std::cos(lambda)) / kDeg;
    return {distance, std::fmod(bearing + 360.0, 360.0)};
}

int64_t days_from_civil(int year, int month, int day) {
    // Howard Hinnant's algorithm.
    year -= month <= 2;
    const int64_t era = (year >= 0 ? year : year - 399) / 400;
    const unsigned yoe = static_cast<unsigned>(year - era * 400);
    const unsigned doy = (153 * (month + (month > 2 ? -3 : 9)) + 2) / 5 + day - 1;
    const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + static_cast<int64_t>(doe) - 719468;
}

int day_of_year(int year, int month, int day) {
    return static_cast<int>(days_from_civil(year, month, day) - days_from_civil(year, 1, 1)) + 1;
}

GpsTime gps_time_from_utc(int year, int month, int day, int hour, int minute, double second) {
    const int64_t gps_epoch_days = days_from_civil(1980, 1, 6);
    const double seconds = static_cast<double>(days_from_civil(year, month, day) - gps_epoch_days) * 86400.0 +
                           hour * 3600.0 + minute * 60.0 + second + kGpsUtcLeapSeconds;
    GpsTime t;
    t.week = static_cast<int>(std::floor(seconds / 604800.0));
    t.time_of_week = seconds - t.week * 604800.0;
    return t;
}

int iso_week(int year, int month, int day) {
    // Weekday 1 = Monday .. 7 = Sunday; 1970-01-01 was a Thursday.
    auto weekday = [](int64_t days) { return static_cast<int>(((days % 7) + 7 + 3) % 7) + 1; };
    const int64_t d = days_from_civil(year, month, day);
    const int64_t thursday = d - weekday(d) + 4;  // Thursday of this ISO week decides the year
    // Year of that Thursday.
    int y = year;
    if (thursday < days_from_civil(year, 1, 1)) y = year - 1;
    else if (thursday >= days_from_civil(year + 1, 1, 1)) y = year + 1;
    return static_cast<int>((thursday - days_from_civil(y, 1, 1)) / 7) + 1;
}

}  // namespace model
