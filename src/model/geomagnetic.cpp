/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "geomagnetic.h"

#include "gnss_geo.h"

#include <algorithm>
#include <cmath>

namespace model {
namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr int kDegree = 12;
constexpr double kEpoch = 2025.0;

struct Coefficient {
    int n, m;
    double g, h, dg, dh;
};

constexpr Coefficient kCoefficients[] = {
#include "wmm2025_coefficients.inc"
};

}  // namespace

double decimal_year(int year, int month, int day) {
    const auto start = days_from_civil(year, 1, 1);
    const double length = static_cast<double>(days_from_civil(year + 1, 1, 1) - start);
    return year + static_cast<double>(days_from_civil(year, month, day) - start) / length;
}

MagneticField magnetic_field(double latitude, double longitude, double altitude_m, double year) {
    const double dt = std::clamp(year, kEpoch, kEpoch + 5.0) - kEpoch;
    // The longitude component divides by the cosine of the latitude.
    const double phi = std::clamp(latitude, -89.999, 89.999) * kPi / 180.0;
    const double lambda = longitude * kPi / 180.0;

    // Geodetic (WGS84) to spherical, in km.
    const double a = 6378.137;
    const double e2 = 0.00669437999014;
    const double height = altitude_m / 1000.0;
    const double rc = a / std::sqrt(1.0 - e2 * std::sin(phi) * std::sin(phi));
    const double p = (rc + height) * std::cos(phi);
    const double z = (rc * (1.0 - e2) + height) * std::sin(phi);
    const double r = std::hypot(p, z);
    const double phi_s = std::asin(z / r);

    // Schmidt semi-normalised Legendre functions of the colatitude and their derivatives.
    const double ct = std::sin(phi_s);
    const double st = std::cos(phi_s);
    double P[kDegree + 1][kDegree + 1] = {};
    double dP[kDegree + 1][kDegree + 1] = {};
    P[0][0] = 1.0;
    for (int n = 1; n <= kDegree; ++n) {
        const double k = n == 1 ? 1.0 : std::sqrt((2.0 * n - 1.0) / (2.0 * n));
        P[n][n] = k * st * P[n - 1][n - 1];
        dP[n][n] = k * (st * dP[n - 1][n - 1] + ct * P[n - 1][n - 1]);
        for (int m = 0; m < n; ++m) {
            const double norm = std::sqrt(static_cast<double>(n * n - m * m));
            const double before = n >= 2 && m <= n - 2 ? std::sqrt(static_cast<double>((n - 1) * (n - 1) - m * m)) : 0.0;
            const double p2 = n >= 2 ? P[n - 2][m] : 0.0;
            const double dp2 = n >= 2 ? dP[n - 2][m] : 0.0;
            P[n][m] = ((2.0 * n - 1.0) * ct * P[n - 1][m] - before * p2) / norm;
            dP[n][m] = ((2.0 * n - 1.0) * (ct * dP[n - 1][m] - st * P[n - 1][m]) - before * dp2) / norm;
        }
    }

    double north = 0.0;  // spherical north, east, down
    double east = 0.0;
    double down = 0.0;
    for (const auto& c : kCoefficients) {
        const double g = c.g + dt * c.dg;
        const double h = c.h + dt * c.dh;
        const double scale = std::pow(6371.2 / r, c.n + 2);
        const double cm = std::cos(c.m * lambda);
        const double sm = std::sin(c.m * lambda);
        north += scale * (g * cm + h * sm) * dP[c.n][c.m];
        east += scale * c.m * (g * sm - h * cm) * P[c.n][c.m] / st;
        down -= scale * (c.n + 1) * (g * cm + h * sm) * P[c.n][c.m];
    }

    // Back to the geodetic vertical.
    const double psi = phi_s - phi;
    const double x = north * std::cos(psi) - down * std::sin(psi);
    const double zd = north * std::sin(psi) + down * std::cos(psi);
    const double horizontal = std::hypot(x, east);
    return {std::atan2(east, x) * 180.0 / kPi, std::atan2(zd, horizontal) * 180.0 / kPi,
            std::hypot(horizontal, zd) / 1000.0};
}

}  // namespace model
