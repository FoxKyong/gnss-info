/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * The way walked since the start (or the last trip reset), kept in memory for
 * the Track page: points in metres east/north of the first fix. Memory is
 * bounded: when full, every second point goes and the spacing doubles, so a
 * long trip gets coarser instead of losing its beginning.
 */

#pragma once

#include "gnss_state.h"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace model {

struct SketchPoint {
    float x{0.0f};  // metres east of the origin
    float y{0.0f};  // metres north of the origin
    bool starts_segment{false};  // not connected to the point before (gap in the fix)
    bool recorded{false};        // a GPX track was being recorded
};

class TrackSketch {
public:
    static constexpr size_t kMaxPoints = 2000;
    static constexpr double kMinSpacingM = 3.0;
    static constexpr double kMaxErrorM = 15.0;  // no points from worse fixes: they would draw jumps

    // Call once per fix epoch (when stats.fixes grows). Uses the same epochs
    // as Trip and the GPX track; standing still adds nothing, but moves the
    // start to a better fix until the first step.
    void update(const GnssState& state, uint64_t now_ms, bool recording = false);
    void reset() { *this = TrackSketch{version_ + 1}; }

    const std::vector<SketchPoint>& points() const { return points_; }
    bool has_position() const { return has_origin_; }
    SketchPoint position() const { return position_; }  // last usable fix
    // Draw a line from the last point to the position? Not while the position only drifts.
    bool joined() const { return joined_; }
    // Back to degrees, for drawing over a map.
    double latitude(const SketchPoint& p) const { return origin_lat_ + p.y / metres_per_deg_lat_; }
    double longitude(const SketchPoint& p) const { return origin_lon_ + p.x / metres_per_deg_lon_; }
    double spacing_m() const { return spacing_m_; }
    uint32_t version() const { return version_; }  // changes with every change of the above

    TrackSketch() = default;

private:
    explicit TrackSketch(uint32_t version) : version_(version) {}
    SketchPoint project(double latitude, double longitude) const;
    void add(SketchPoint point);
    void thin();

    std::vector<SketchPoint> points_;
    SketchPoint position_;
    bool has_origin_{false};
    double origin_lat_{0.0}, origin_lon_{0.0};
    double metres_per_deg_lat_{0.0}, metres_per_deg_lon_{0.0};
    double spacing_m_{kMinSpacingM};
    uint64_t last_good_ms_{0};
    double start_error_m_{0.0};
    bool joined_{false};
    uint32_t version_{0};
};

// Metres to pixels, north up.
struct SketchView {
    double centre_x{0.0}, centre_y{0.0};  // metres, shown in the middle
    double metres_per_px{1.0};

    int px(double x, int width) const;
    int py(double y, int height) const;
};

// The whole track and the position inside width x height with a margin; never
// closer than min_metres across the smaller side, so standing is not noise.
SketchView fit_sketch(const TrackSketch& sketch, int width, int height, int margin, double min_metres = 60.0);

// Longest 1, 2 or 5 x 10^n metres that fits into max_px.
double scale_bar_metres(double metres_per_px, int max_px);

}  // namespace model
