/*
 * SPDX-License-Identifier: MIT
 */

#include "gnss/sky_plot.h"

#include "gnss/canvas_draw.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

namespace gnssui {
namespace {

constexpr double kDegToRad = 3.14159265358979323846 / 180.0;

}  // namespace

SkyPlot::SkyPlot(lv_obj_t* parent, int x, int y, int size, Options options)
    : size_(size), options_(options) {
    buffer_ = lv_draw_buf_create(static_cast<uint32_t>(size), static_cast<uint32_t>(size),
                                 LV_COLOR_FORMAT_RGB565, 0);
    canvas_ = lv_canvas_create(parent);
    lv_obj_set_pos(canvas_, x, y);
    if (buffer_) {
        lv_canvas_set_draw_buf(canvas_, buffer_);
    }
    // The canvas may be deleted with its parent before this object; drop the pointer then.
    lv_obj_add_event_cb(canvas_, delete_cb, LV_EVENT_DELETE, this);
}

SkyPlot::~SkyPlot() {
    if (canvas_) {
        lv_obj_remove_event_cb_with_user_data(canvas_, delete_cb, this);
        lv_obj_delete(canvas_);
        canvas_ = nullptr;
    }
    if (buffer_) {
        lv_draw_buf_destroy(buffer_);
        buffer_ = nullptr;
    }
}

void SkyPlot::delete_cb(lv_event_t* event) {
    auto* self = static_cast<SkyPlot*>(lv_event_get_user_data(event));
    if (self) {
        self->canvas_ = nullptr;
    }
}

void SkyPlot::update(const UiContext& ui, const model::GnssState& state) {
    if (!canvas_ || !buffer_) {
        return;
    }
    const auto& c = ui.colors;
    lv_canvas_fill_bg(canvas_, c.background, LV_OPA_COVER);

    lv_layer_t layer;
    lv_canvas_init_layer(canvas_, &layer);

    const int label_margin = 9;
    const int cx = size_ / 2;
    const int cy = size_ / 2;
    const int radius = size_ / 2 - label_margin;

    // Horizon and 30°/60° elevation rings, N-S / E-W axes.
    draw::circle(&layer, cx, cy, radius, c.label, 1);
    draw::circle(&layer, cx, cy, radius * 2 / 3, c.grid, 1);
    draw::circle(&layer, cx, cy, radius / 3, c.grid, 1);
    draw::line(&layer, cx, cy - radius, cx, cy + radius, c.grid, 1);
    draw::line(&layer, cx - radius, cy, cx + radius, cy, c.grid, 1);

    // Obstacles for PRN label placement: cardinal letters, dots, placed labels.
    std::vector<lv_area_t> taken;
    auto overlaps = [&](const lv_area_t& a) {
        if (a.x1 < 0 || a.y1 < 0 || a.x2 >= size_ || a.y2 >= size_) {
            return true;
        }
        for (const auto& b : taken) {
            if (a.x1 <= b.x2 && a.x2 >= b.x1 && a.y1 <= b.y2 && a.y2 >= b.y1) {
                return true;
            }
        }
        return false;
    };

    const int text_offset = radius + label_margin / 2 + 1;
    const int small_h = lv_font_get_line_height(ui.fonts.small);
    struct Cardinal {
        const char* text;
        int x, y;
        lv_color_t color;
    };
    const Cardinal cardinals[4] = {{"N", cx, cy - text_offset, c.accent},
                                   {"E", cx + text_offset, cy, c.label},
                                   {"S", cx, cy + text_offset, c.label},
                                   {"W", cx - text_offset, cy, c.label}};
    for (const auto& k : cardinals) {
        draw::text(&layer, ui.fonts.small, k.color, k.x, k.y, k.text);
        taken.push_back({k.x - 4, k.y - small_h / 2, k.x + 4, k.y + small_h / 2});
    }

    // Course over ground when moving.
    if (options_.show_course && state.has_fix() && !std::isnan(state.course_deg) &&
        !std::isnan(state.speed_kmh) && state.speed_kmh > 1.0) {
        const double a = state.course_deg * kDegToRad;
        const int tx = cx + static_cast<int>(std::lround(std::sin(a) * radius));
        const int ty = cy - static_cast<int>(std::lround(std::cos(a) * radius));
        draw::line(&layer, cx, cy, tx, ty, c.accent, 2, LV_OPA_70);
    }

    struct Placed {
        const model::Satellite* sat;
        int x, y;
    };
    std::vector<Placed> placed;
    for (const auto& sat : state.satellites) {
        if (sat.elevation < 0 || sat.azimuth < 0) {
            continue;
        }
        const double r = radius * (90.0 - std::fmin(sat.elevation, 90)) / 90.0;
        const double a = sat.azimuth * kDegToRad;
        placed.push_back({&sat, cx + static_cast<int>(std::lround(std::sin(a) * r)),
                          cy - static_cast<int>(std::lround(std::cos(a) * r))});
    }
    // Used satellites last, so they are drawn on top; labelled first.
    std::stable_sort(placed.begin(), placed.end(),
                     [](const Placed& a, const Placed& b) { return !a.sat->used && b.sat->used; });

    const int dot = options_.dot_radius;
    for (const auto& p : placed) {
        const lv_color_t color = system_color(ui, p.sat->system);
        if (p.sat->used) {
            draw::dot(&layer, p.x, p.y, dot, color, LV_OPA_COVER, 0);
        }
        else if (p.sat->best_snr() > 0) {
            draw::dot(&layer, p.x, p.y, dot, color, LV_OPA_40, 1);
        }
        else {
            draw::dot(&layer, p.x, p.y, dot - 1, color, LV_OPA_TRANSP, 1);
        }
        taken.push_back({p.x - dot, p.y - dot, p.x + dot, p.y + dot});
    }

    if (options_.show_prn) {
        for (auto it = placed.rbegin(); it != placed.rend(); ++it) {
            char prn[8];
            std::snprintf(prn, sizeof(prn), "%d", it->sat->prn);
            lv_point_t size;
            lv_text_get_size(&size, prn, ui.fonts.small, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
            const int w = size.x;
            const int h = small_h - 2;
            const int gap = dot + 1;
            // Candidate centres: below, above, right, left, then diagonals.
            const int candidates[8][2] = {{0, gap + h / 2},          {0, -(gap + h / 2)},
                                          {gap + w / 2 + 1, 0},      {-(gap + w / 2 + 1), 0},
                                          {gap + w / 2, gap + h / 2}, {-(gap + w / 2), gap + h / 2},
                                          {gap + w / 2, -(gap + h / 2)}, {-(gap + w / 2), -(gap + h / 2)}};
            for (const auto& offset : candidates) {
                const int lx = it->x + offset[0];
                const int ly = it->y + offset[1];
                const lv_area_t area{lx - w / 2, ly - h / 2, lx + w / 2, ly + h / 2};
                if (overlaps(area)) {
                    continue;
                }
                draw::text(&layer, ui.fonts.small, it->sat->used ? c.text : c.text_dim, lx, ly, prn);
                taken.push_back(area);
                break;
            }
        }
    }

    lv_canvas_finish_layer(canvas_, &layer);
}

}  // namespace gnssui
