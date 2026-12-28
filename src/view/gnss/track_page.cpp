/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "gnss/track_page.h"

#include "gnss/canvas_draw.h"
#include "gnss_geo.h"
#include "gnss_viewmodel.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>

namespace gnssui {
namespace {

constexpr int kCanvasWidth = 196;
constexpr int kCanvasHeight = kContentHeight;
constexpr int kMargin = 12;  // room for the markers
constexpr int kSideX = kCanvasWidth + 5;
constexpr int kRowHeight = 16;

// Metres from the position to the upper and lower edge; 0 = the whole way.
constexpr double kZooms[] = {0.0, 100.0, 200.0, 500.0, 1000.0, 2000.0, 5000.0};
constexpr int kZoomCount = static_cast<int>(sizeof(kZooms) / sizeof(kZooms[0]));

std::string scale_text(double metres) {
    char text[24];
    if (metres >= 1000.0) {
        std::snprintf(text, sizeof(text), "%.0f km", metres / 1000.0);
    }
    else {
        std::snprintf(text, sizeof(text), "%.0f m", metres);
    }
    return text;
}

}  // namespace

TrackPage::~TrackPage() {
    if (canvas_) {
        lv_obj_remove_event_cb_with_user_data(canvas_, delete_cb, this);
        lv_obj_delete(canvas_);
    }
    if (buffer_) {
        lv_draw_buf_destroy(buffer_);
    }
}

void TrackPage::delete_cb(lv_event_t* event) {
    if (auto* self = static_cast<TrackPage*>(lv_event_get_user_data(event))) {
        self->canvas_ = nullptr;
    }
}

void TrackPage::build(lv_obj_t* parent, UiContext& ui) {
    buffer_ = lv_draw_buf_create(kCanvasWidth, kCanvasHeight, LV_COLOR_FORMAT_RGB565, 0);
    canvas_ = lv_canvas_create(parent);
    lv_obj_set_pos(canvas_, 0, 0);
    if (buffer_) {
        lv_canvas_set_draw_buf(canvas_, buffer_);
    }
    // The canvas may be deleted with its parent before this page.
    lv_obj_add_event_cb(canvas_, delete_cb, LV_EVENT_DELETE, this);

    make_vline(parent, ui, kCanvasWidth + 1, 2, kContentHeight - 4);
    static constexpr const char* kLabels[kRows] = {"Distance", "To start", "Bearing", "Speed", "View", "GPX"};
    for (size_t i = 0; i < kRows; ++i) {
        rows_[i] = make_info_row(parent, ui, kSideX, 4 + static_cast<int>(i) * kRowHeight,
                                 kWidth - kSideX - 4, kLabels[i]);
    }
    update(ui);
}

void TrackPage::draw(UiContext& ui) {
    if (!canvas_ || !buffer_) {
        return;
    }
    const auto& c = ui.colors;
    const auto& sketch = ui.gnss.track_sketch();
    lv_canvas_fill_bg(canvas_, c.background, LV_OPA_COVER);
    lv_layer_t layer;
    lv_canvas_init_layer(canvas_, &layer);

    if (!sketch.has_position()) {
        draw::text(&layer, ui.fonts.body, c.text_dim, kCanvasWidth / 2, kCanvasHeight / 2, "Waiting for a fix");
        lv_canvas_finish_layer(canvas_, &layer);
        return;
    }

    const auto here = sketch.position();
    const double zoom = kZooms[ui.settings.track_zoom];
    if (zoom > 0.0) {
        view_.centre_x = here.x;
        view_.centre_y = here.y;
        view_.metres_per_px = zoom / (kCanvasHeight / 2.0);
    }
    else {
        view_ = model::fit_sketch(sketch, kCanvasWidth, kCanvasHeight, kMargin);
    }

    // The line, without points that fall on the same pixels as the one before.
    const auto& points = sketch.points();
    // Far outside coordinates are clamped: LVGL lines take 16-bit-sized values well.
    const auto x_of = [this](const model::SketchPoint& p) { return std::clamp(view_.px(p.x, kCanvasWidth), -4000, 4000); };
    const auto y_of = [this](const model::SketchPoint& p) { return std::clamp(view_.py(p.y, kCanvasHeight), -4000, 4000); };
    const auto segment = [&](int x1, int y1, int x2, int y2, bool recorded) {
        const bool outside = (x1 < 0 && x2 < 0) || (y1 < 0 && y2 < 0) || (x1 >= kCanvasWidth && x2 >= kCanvasWidth) ||
                             (y1 >= kCanvasHeight && y2 >= kCanvasHeight);
        if (!outside) {
            draw::line(&layer, x1, y1, x2, y2, recorded ? c.bad : c.accent, 2);
        }
    };
    int last_x = 0;
    int last_y = 0;
    for (size_t i = 0; i < points.size(); ++i) {
        const int x = x_of(points[i]);
        const int y = y_of(points[i]);
        if (points[i].starts_segment) {
            last_x = x;
            last_y = y;
            continue;
        }
        const bool segment_end = i + 1 == points.size() || points[i + 1].starts_segment;
        if (!segment_end && std::abs(x - last_x) < 2 && std::abs(y - last_y) < 2) {
            continue;
        }
        segment(last_x, last_y, x, y, points[i].recorded);
        last_x = x;
        last_y = y;
    }
    const int hx = x_of(here);
    const int hy = y_of(here);
    if (!points.empty()) {
        if (sketch.joined()) {
            segment(last_x, last_y, hx, hy, here.recorded);  // from the last kept point to the position
        }
        draw::circle(&layer, x_of(points.front()), y_of(points.front()), 5, c.warn, 2);
    }
    if (ui.gnss.course_valid()) {
        const double a = ui.gnss.course_deg() * 3.14159265358979323846 / 180.0;
        draw::line(&layer, hx, hy, hx + static_cast<int>(std::lround(std::sin(a) * 14)),
                   hy - static_cast<int>(std::lround(std::cos(a) * 14)), c.text, 2);
    }
    draw::dot(&layer, hx, hy, 4, c.text, LV_OPA_COVER, 0);

    // North arrow, upper right.
    const int nx = kCanvasWidth - 10;
    draw::text(&layer, ui.fonts.small, c.label, nx, 8, "N");
    draw::line(&layer, nx, 16, nx, 30, c.label, 1);
    draw::line(&layer, nx, 16, nx - 3, 20, c.label, 1);
    draw::line(&layer, nx, 16, nx + 3, 20, c.label, 1);

    // Scale bar, lower left.
    const double bar = model::scale_bar_metres(view_.metres_per_px, 60);
    const int bar_px = static_cast<int>(std::lround(bar / view_.metres_per_px));
    const int by = kCanvasHeight - 5;
    draw::line(&layer, 5, by, 5 + bar_px, by, c.label, 1);
    draw::line(&layer, 5, by - 3, 5, by, c.label, 1);
    draw::line(&layer, 5 + bar_px, by - 3, 5 + bar_px, by, c.label, 1);
    draw::text(&layer, ui.fonts.small, c.label, 5, by - 9, scale_text(bar).c_str(), LV_TEXT_ALIGN_LEFT);

    lv_canvas_finish_layer(canvas_, &layer);
}

void TrackPage::update(UiContext& ui) {
    const auto& s = ui.gnss.state();
    const auto& c = ui.colors;
    const auto& st = ui.gnss.trip().stats();
    const auto& sketch = ui.gnss.track_sketch();
    const int zoom = ui.settings.track_zoom;

    if (sketch.version() != drawn_version_ || zoom != drawn_zoom_) {
        draw(ui);
        drawn_version_ = sketch.version();
        drawn_zoom_ = zoom;
    }

    set_text(rows_[0].value, format_distance(st.distance_m));
    std::string to_start = model::kUnknown;
    std::string bearing = model::kUnknown;
    if (st.started && s.has_fix()) {
        const auto back = model::geodesic(s.latitude, s.longitude, st.start_lat, st.start_lon);
        to_start = format_distance(back.distance_m);
        bearing = "here";
        if (back.distance_m >= 1.0) {
            char text[24];
            std::snprintf(text, sizeof(text), "%.0f° %s", back.initial_bearing_deg,
                          model::cardinal_16(back.initial_bearing_deg));
            bearing = text;
        }
    }
    set_text(rows_[1].value, to_start);
    set_text(rows_[2].value, bearing);
    set_text(rows_[3].value, s.has_fix() ? model::format_number(s.speed_kmh, 1, " km/h") : std::string(model::kUnknown));
    set_text(rows_[4].value, kZooms[zoom] > 0.0 ? "±" + scale_text(kZooms[zoom]) : std::string("All"));
    recording_ = ui.gnss.track_recording();
    set_text(rows_[5].value, recording_ ? "REC " + std::to_string(ui.gnss.track_points()) : std::string("off"));
    set_text_color(rows_[5].value, recording_ ? c.bad : c.text_dim);
}

bool TrackPage::on_key(uint32_t key, UiContext& ui) {
    if (key == '6') {
        ui.settings.track_zoom = (ui.settings.track_zoom + 1) % kZoomCount;
        update(ui);
        return true;
    }
    if (key == '7') {
        if (ui.gnss.track_recording()) {
            ui.gnss.stop_track();
        }
        else {
            ui.gnss.start_track();
        }
        update(ui);
        return true;
    }
    return false;
}

}  // namespace gnssui
