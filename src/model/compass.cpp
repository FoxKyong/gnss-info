/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "compass.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <sstream>
#include <utility>

namespace model {
namespace {

constexpr double kNan = std::numeric_limits<double>::quiet_NaN();
constexpr double kRadToDeg = 180.0 / 3.14159265358979323846;
constexpr double kMinForward = 0.1;   // top edge within about 6° of vertical: no heading
constexpr double kMinCoverage = 0.7;  // of 26 directions

using Matrix3 = std::array<std::array<double, 3>, 3>;

double dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
double norm(const Vec3& v) { return std::sqrt(dot(v, v)); }
Vec3 scaled(const Vec3& v, double k) { return {v.x * k, v.y * k, v.z * k}; }
Vec3 minus(const Vec3& a, const Vec3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec3 cross(const Vec3& a, const Vec3& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

// Gaussian elimination with partial pivoting; false when (nearly) singular.
template <size_t N>
bool solve(std::array<std::array<double, N + 1>, N>& m, std::array<double, N>& x) {
    for (size_t col = 0; col < N; ++col) {
        size_t pivot = col;
        for (size_t row = col + 1; row < N; ++row) {
            if (std::fabs(m[row][col]) > std::fabs(m[pivot][col])) pivot = row;
        }
        if (!(std::fabs(m[pivot][col]) > 1e-9)) {
            return false;
        }
        std::swap(m[col], m[pivot]);
        for (size_t row = 0; row < N; ++row) {
            if (row == col) continue;
            const double f = m[row][col] / m[col][col];
            for (size_t k = col; k <= N; ++k) m[row][k] -= f * m[col][k];
        }
    }
    for (size_t i = 0; i < N; ++i) x[i] = m[i][N] / m[i][i];
    return true;
}

// Eigenvalues (diagonal of a) and eigenvectors (columns of v) of a symmetric matrix, Jacobi.
void eigen(Matrix3& a, Matrix3& v) {
    v = {{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}};
    for (int sweep = 0; sweep < 30; ++sweep) {
        if (std::fabs(a[0][1]) + std::fabs(a[0][2]) + std::fabs(a[1][2]) < 1e-14) return;
        for (int p = 0; p < 2; ++p) {
            for (int q = p + 1; q < 3; ++q) {
                if (a[p][q] == 0.0) continue;
                const double theta = 0.5 * std::atan2(2.0 * a[p][q], a[q][q] - a[p][p]);
                const double c = std::cos(theta);
                const double s = std::sin(theta);
                for (int k = 0; k < 3; ++k) {
                    const double kp = a[k][p], kq = a[k][q];
                    a[k][p] = c * kp - s * kq;
                    a[k][q] = s * kp + c * kq;
                }
                for (int k = 0; k < 3; ++k) {
                    const double pk = a[p][k], qk = a[q][k];
                    a[p][k] = c * pk - s * qk;
                    a[q][k] = s * pk + c * qk;
                }
                for (int k = 0; k < 3; ++k) {
                    const double kp = v[k][p], kq = v[k][q];
                    v[k][p] = c * kp - s * kq;
                    v[k][q] = s * kp + c * kq;
                }
            }
        }
    }
}

// Which of the 26 neighbour directions of a cube (faces, edges, corners) v points to.
int direction_of(const Vec3& v) {
    const double n = norm(v);
    if (!(n > 0.0)) return -1;
    const auto step = [n](double c) { return c / n > 0.38 ? 2 : c / n < -0.38 ? 0 : 1; };
    return step(v.x) * 9 + step(v.y) * 3 + step(v.z);
}

double coverage_around(const std::vector<Vec3>& samples, const Vec3& centre) {
    std::array<bool, 27> seen{};
    for (const auto& s : samples) {
        const int d = direction_of(minus(s, centre));
        if (d >= 0) seen[static_cast<size_t>(d)] = true;
    }
    seen[13] = false;  // the middle is no direction
    return static_cast<double>(std::count(seen.begin(), seen.end(), true)) / 26.0;
}

}  // namespace

double magnetic_heading_deg(const Vec3& accel, const Vec3& magnetic) {
    const double g = norm(accel);
    if (!(g > 0.0) || !(norm(magnetic) > 0.0)) {
        return kNan;
    }
    const Vec3 up = scaled(accel, 1.0 / g);
    const Vec3 north = minus(magnetic, scaled(up, dot(magnetic, up)));
    const double horizontal = norm(north);
    if (!(horizontal > 1e-6) || std::hypot(up.x, up.z) < kMinForward) {
        return kNan;
    }
    const Vec3 east = cross(north, up);
    const double heading = std::atan2(east.y, north.y) * kRadToDeg;  // of the top edge, (0, 1, 0)
    return heading < 0.0 ? heading + 360.0 : heading;
}

double magnetic_inclination_deg(const Vec3& accel, const Vec3& magnetic) {
    const double g = norm(accel);
    const double f = norm(magnetic);
    if (!(g > 0.0) || !(f > 0.0)) {
        return kNan;
    }
    return -std::asin(std::clamp(dot(accel, magnetic) / (g * f), -1.0, 1.0)) * kRadToDeg;
}

Vec3 MagneticCalibration::apply(const Vec3& raw) const {
    const Vec3 d = minus(raw, offset);
    return {xx * d.x + xy * d.y + xz * d.z, xy * d.x + yy * d.y + yz * d.z, xz * d.x + yz * d.y + zz * d.z};
}

namespace {
constexpr const char* kCalibrationKeys[] = {"offset_x", "offset_y", "offset_z", "xx", "yy", "zz", "xy", "xz", "yz"};
constexpr size_t kCalibrationValues = 9;
}  // namespace

std::string calibration_to_text(const MagneticCalibration& c) {
    const double values[kCalibrationValues] = {c.offset.x, c.offset.y, c.offset.z, c.xx, c.yy, c.zz, c.xy, c.xz, c.yz};
    std::string text;
    for (size_t i = 0; i < kCalibrationValues; ++i) {
        char line[64];
        std::snprintf(line, sizeof(line), "%s=%.6f\n", kCalibrationKeys[i], values[i]);
        text += line;
    }
    return text;
}

MagneticCalibration calibration_from_text(const std::string& text) {
    std::array<double, kCalibrationValues> values{};
    std::array<bool, kCalibrationValues> found{};
    std::istringstream input(text);
    std::string line;
    while (std::getline(input, line)) {
        const size_t equals = line.find('=');
        if (line.empty() || line.front() == '#' || equals == std::string::npos) continue;
        for (size_t i = 0; i < kCalibrationValues; ++i) {
            if (line.compare(0, equals, kCalibrationKeys[i]) != 0) continue;
            const char* begin = line.c_str() + equals + 1;
            char* end = nullptr;
            values[i] = std::strtod(begin, &end);
            found[i] = end != begin && std::isfinite(values[i]);
        }
    }
    MagneticCalibration c;
    if (!std::all_of(found.begin(), found.end(), [](bool f) { return f; })) return c;
    c.offset = {values[0], values[1], values[2]};
    c.xx = values[3];
    c.yy = values[4];
    c.zz = values[5];
    c.xy = values[6];
    c.xz = values[7];
    c.yz = values[8];
    // Positive definite and of about unit size, as fit() makes it.
    const double minor = c.xx * c.yy - c.xy * c.xy;
    const double det = c.xx * (c.yy * c.zz - c.yz * c.yz) - c.xy * (c.xy * c.zz - c.yz * c.xz) +
                       c.xz * (c.xy * c.yz - c.yy * c.xz);
    c.valid = c.xx > 0.0 && minor > 0.0 && det > 0.5 && det < 2.0;
    return c;
}

void CompassFilter::add(const Vec3& accel, const Vec3& magnetic, double dt_s) {
    const double k = started_ ? 1.0 - std::exp(-std::max(dt_s, 0.0) / kTimeConstantS) : 1.0;
    const auto mix = [k](const Vec3& old, const Vec3& now) {
        return Vec3{old.x + k * (now.x - old.x), old.y + k * (now.y - old.y), old.z + k * (now.z - old.z)};
    };
    accel_ = mix(accel_, accel);
    magnetic_ = mix(magnetic_, magnetic);
    started_ = true;
}

double strength(const Vec3& v) { return norm(v); }

double tilt_deg(const Vec3& accel) {
    const double g = norm(accel);
    return g > 0.0 ? std::acos(std::clamp(accel.z / g, -1.0, 1.0)) * kRadToDeg : kNan;
}

bool MagneticCalibrator::add(const Vec3& raw) {
    if (!std::isfinite(raw.x) || !std::isfinite(raw.y) || !std::isfinite(raw.z) || samples_.size() >= kMaxSamples ||
        (!samples_.empty() && norm(minus(raw, samples_.back())) < kMinStepUt)) {
        return false;
    }
    samples_.push_back(raw);
    return true;
}

double MagneticCalibrator::coverage() const {
    if (samples_.empty()) {
        return 0.0;
    }
    Vec3 low = samples_.front();
    Vec3 high = low;
    for (const auto& s : samples_) {
        low = {std::min(low.x, s.x), std::min(low.y, s.y), std::min(low.z, s.z)};
        high = {std::max(high.x, s.x), std::max(high.y, s.y), std::max(high.z, s.z)};
    }
    return coverage_around(samples_, {(low.x + high.x) / 2, (low.y + high.y) / 2, (low.z + high.z) / 2});
}

MagneticCalibrator::Result MagneticCalibrator::fit(MagneticCalibration& calibration) const {
    if (samples_.size() < kMinSamples) {
        return Result::NeedsMoreSamples;
    }
    // Centred and scaled readings keep the equations well conditioned.
    Vec3 mean;
    for (const auto& s : samples_) mean = {mean.x + s.x, mean.y + s.y, mean.z + s.z};
    mean = scaled(mean, 1.0 / static_cast<double>(samples_.size()));
    double spread = 0.0;
    for (const auto& s : samples_) spread += dot(minus(s, mean), minus(s, mean));
    spread = std::sqrt(spread / static_cast<double>(samples_.size()));
    if (!(spread > 0.0)) {
        return Result::NeedsMoreDirections;
    }

    // Least squares: a x² + b y² + c z² + 2d xy + 2e xz + 2f yz + 2g x + 2h y + 2i z = 1.
    std::array<std::array<double, 10>, 9> m{};
    for (const auto& s : samples_) {
        const Vec3 p = scaled(minus(s, mean), 1.0 / spread);
        const std::array<double, 9> row = {p.x * p.x,     p.y * p.y,     p.z * p.z, 2 * p.x * p.y, 2 * p.x * p.z,
                                           2 * p.y * p.z, 2 * p.x,       2 * p.y,   2 * p.z};
        for (size_t i = 0; i < 9; ++i) {
            for (size_t j = 0; j < 9; ++j) m[i][j] += row[i] * row[j];
            m[i][9] += row[i];
        }
    }
    std::array<double, 9> q{};
    if (!solve<9>(m, q)) {
        return Result::NeedsMoreDirections;
    }
    std::array<std::array<double, 4>, 3> centre_eq = {
        {{q[0], q[3], q[4], -q[6]}, {q[3], q[1], q[5], -q[7]}, {q[4], q[5], q[2], -q[8]}}};
    std::array<double, 3> c{};
    if (!solve<3>(centre_eq, c)) {
        return Result::NeedsMoreDirections;
    }
    const Vec3 centre{c[0], c[1], c[2]};
    const double k = 1.0 - (q[6] * c[0] + q[7] * c[1] + q[8] * c[2]);
    Matrix3 a = {{{q[0] / k, q[3] / k, q[4] / k}, {q[3] / k, q[1] / k, q[5] / k}, {q[4] / k, q[5] / k, q[2] / k}}};
    Matrix3 v{};
    eigen(a, v);
    std::array<double, 3> axis{};  // half axes of the ellipsoid
    for (size_t i = 0; i < 3; ++i) {
        if (!(a[i][i] > 0.0)) {
            return Result::NeedsMoreDirections;  // not an ellipsoid
        }
        axis[i] = 1.0 / std::sqrt(a[i][i]);
    }
    const auto [shortest, longest] = std::minmax_element(axis.begin(), axis.end());
    const double radius = std::cbrt(axis[0] * axis[1] * axis[2]);

    // The ellipsoid becomes a sphere of the same volume.
    MagneticCalibration result;
    Matrix3 w{};
    for (size_t i = 0; i < 3; ++i) {
        for (size_t j = 0; j < 3; ++j) {
            for (size_t e = 0; e < 3; ++e) w[i][j] += v[i][e] * v[j][e] * radius / axis[e];
        }
    }
    result.xx = w[0][0];
    result.yy = w[1][1];
    result.zz = w[2][2];
    result.xy = w[0][1];
    result.xz = w[0][2];
    result.yz = w[1][2];
    result.offset = {mean.x + centre.x * spread, mean.y + centre.y * spread, mean.z + centre.z * spread};

    if (coverage_around(samples_, result.offset) < kMinCoverage) {
        return Result::NeedsMoreDirections;
    }
    const double strength = radius * spread;
    double error = 0.0;
    for (const auto& s : samples_) {
        const double d = norm(result.apply(s)) / strength - 1.0;
        error += d * d;
    }
    residual_ = std::sqrt(error / static_cast<double>(samples_.size()));
    if (!(residual_ <= kMaxResidual) || *longest > kMaxAxisRatio * *shortest || strength < kMinStrengthUt ||
        strength > kMaxStrengthUt) {
        return Result::Disturbed;
    }
    result.valid = true;
    calibration = result;
    return Result::Ok;
}

}  // namespace model
