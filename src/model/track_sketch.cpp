/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "track_sketch.h"

#include "track.h"

#include <algorithm>
#include <cmath>

namespace model {
namespace {

constexpr double kPi = 3.14159265358979323846;

}  // namespace

SketchPoint TrackSketch::project(double latitude, double longitude) const {
    double dlon = longitude - origin_lon_;
    if (dlon > 180.0) dlon -= 360.0;  // across the 180° meridian
    if (dlon < -180.0) dlon += 360.0;
    SketchPoint p;
    p.x = static_cast<float>(dlon * metres_per_deg_lon_);
    p.y = static_cast<float>((latitude - origin_lat_) * metres_per_deg_lat_);
    return p;
}

void TrackSketch::update(const GnssState& s, uint64_t now_ms, bool recording) {
    if (!TrackPolicy::usable(s)) {
        return;
    }
    if (!has_origin_) {
        // Radii of the WGS84 ellipsoid at the origin: exact near it, and good
        // for a sketch over the distances of a day trip.
        const double a = 6378137.0;
        const double e2 = 0.00669437999014;
        const double phi = s.latitude * kPi / 180.0;
        const double w = std::sqrt(1.0 - e2 * std::sin(phi) * std::sin(phi));
        metres_per_deg_lat_ = a * (1.0 - e2) / (w * w * w) * kPi / 180.0;
        metres_per_deg_lon_ = a / w * std::cos(phi) * kPi / 180.0;
        origin_lat_ = s.latitude;
        origin_lon_ = s.longitude;
        has_origin_ = true;
    }
    position_ = project(s.latitude, s.longitude);
    position_.recorded = recording;
    ++version_;

    joined_ = false;
    const double error = horizontal_error_m(s);
    if (error > kMaxErrorM) {  // false for NaN: unknown is good enough
        return;
    }
    const bool gap = last_good_ms_ != 0 && now_ms - last_good_ms_ > TrackPolicy::kGapMs;
    last_good_ms_ = now_ms;
    if (points_.empty() || gap) {
        SketchPoint start = position_;
        start.starts_segment = true;
        add(start);
        start_error_m_ = error;
        return;
    }
    const bool moving = !std::isnan(s.speed_kmh) && s.speed_kmh >= TrackPolicy::kMovingKmh;
    auto& last = points_.back();
    if (last.starts_segment && !moving && error < start_error_m_) {
        // The first fixes are the worst ones: they must not leave a line behind.
        last.x = position_.x;
        last.y = position_.y;
        start_error_m_ = error;
    }
    const double distance = std::hypot(position_.x - last.x, position_.y - last.y);
    joined_ = moving || distance <= spacing_m_;
    if (moving && distance >= spacing_m_) {
        add(position_);
    }
}

void TrackSketch::add(SketchPoint point) {
    if (points_.size() >= kMaxPoints) {
        thin();
    }
    points_.push_back(point);
}

void TrackSketch::thin() {
    std::vector<SketchPoint> kept;
    kept.reserve(kMaxPoints);
    bool keep = true;
    for (size_t i = 0; i < points_.size(); ++i) {
        const bool segment_end = i + 1 == points_.size() || points_[i + 1].starts_segment;
        if (points_[i].starts_segment || segment_end || keep) {
            kept.push_back(points_[i]);
            keep = false;
        }
        else {
            keep = true;
        }
    }
    if (kept.size() > kMaxPoints * 3 / 4) {
        // Mostly short segments: drop the oldest, or thinning would run for every point.
        kept.erase(kept.begin(), kept.begin() + static_cast<std::ptrdiff_t>(kept.size() - kMaxPoints / 2));
        kept.front().starts_segment = true;
    }
    points_ = std::move(kept);
    points_.reserve(kMaxPoints);
    spacing_m_ *= 2.0;
}

int SketchView::px(double x, int width) const {
    return static_cast<int>(std::lround(width / 2.0 + (x - centre_x) / metres_per_px));
}

int SketchView::py(double y, int height) const {
    return static_cast<int>(std::lround(height / 2.0 - (y - centre_y) / metres_per_px));
}

SketchView fit_sketch(const TrackSketch& sketch, int width, int height, int margin, double min_metres) {
    const auto here = sketch.position();
    double min_x = here.x, max_x = here.x, min_y = here.y, max_y = here.y;
    for (const auto& p : sketch.points()) {
        min_x = std::min<double>(min_x, p.x);
        max_x = std::max<double>(max_x, p.x);
        min_y = std::min<double>(min_y, p.y);
        max_y = std::max<double>(max_y, p.y);
    }
    const int inner_w = std::max(1, width - 2 * margin);
    const int inner_h = std::max(1, height - 2 * margin);
    SketchView view;
    view.centre_x = (min_x + max_x) / 2.0;
    view.centre_y = (min_y + max_y) / 2.0;
    view.metres_per_px = std::max({(max_x - min_x) / inner_w, (max_y - min_y) / inner_h,
                                   min_metres / std::min(inner_w, inner_h)});
    return view;
}

double scale_bar_metres(double metres_per_px, int max_px) {
    const double max_metres = metres_per_px * max_px;
    if (!(max_metres > 0.0)) {
        return 0.0;
    }
    const double decade = std::pow(10.0, std::floor(std::log10(max_metres)));
    for (const double step : {5.0, 2.0}) {
        if (step * decade <= max_metres) {
            return step * decade;
        }
    }
    return decade;
}

}  // namespace model
