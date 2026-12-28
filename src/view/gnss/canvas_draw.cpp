/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "gnss/canvas_draw.h"

#include <algorithm>

namespace gnssui::draw {

void circle(lv_layer_t* layer, int cx, int cy, int r, lv_color_t color, int width) {
    lv_draw_arc_dsc_t arc;
    lv_draw_arc_dsc_init(&arc);
    arc.center = {cx, cy};
    arc.radius = static_cast<uint16_t>(r);
    arc.start_angle = 0;
    arc.end_angle = 360;
    arc.width = width;
    arc.color = color;
    lv_draw_arc(layer, &arc);
}

void line(lv_layer_t* layer, int x1, int y1, int x2, int y2, lv_color_t color, int width,
          lv_opa_t opa, int dash) {
    lv_draw_line_dsc_t dsc;
    lv_draw_line_dsc_init(&dsc);
    dsc.p1 = {static_cast<lv_value_precise_t>(x1), static_cast<lv_value_precise_t>(y1)};
    dsc.p2 = {static_cast<lv_value_precise_t>(x2), static_cast<lv_value_precise_t>(y2)};
    dsc.color = color;
    dsc.width = width;
    dsc.opa = opa;
    if (dash > 0) {
        dsc.dash_width = dash;
        dsc.dash_gap = dash;
    }
    else {
        dsc.round_start = 1;
        dsc.round_end = 1;
    }
    lv_draw_line(layer, &dsc);
}

void dot(lv_layer_t* layer, int cx, int cy, int r, lv_color_t color, lv_opa_t fill_opa, int border) {
    rect(layer, cx - r, cy - r, cx + r, cy + r, color, fill_opa, border);
}

void rect(lv_layer_t* layer, int x1, int y1, int x2, int y2, lv_color_t color, lv_opa_t fill_opa,
          int border, lv_opa_t border_opa) {
    lv_draw_rect_dsc_t dsc;
    lv_draw_rect_dsc_init(&dsc);
    // Round only small squares (dots); bars stay square.
    dsc.radius = (x2 - x1 <= 12 && y2 - y1 <= 12) ? LV_RADIUS_CIRCLE : 1;
    dsc.bg_color = color;
    dsc.bg_opa = fill_opa;
    dsc.border_color = color;
    dsc.border_width = border;
    dsc.border_opa = border_opa;
    lv_area_t area{x1, y1, x2, y2};
    lv_draw_rect(layer, &dsc, &area);
}

void text(lv_layer_t* layer, const lv_font_t* font, lv_color_t color, int cx, int cy, const char* text,
          lv_text_align_t align) {
    lv_draw_label_dsc_t dsc;
    lv_draw_label_dsc_init(&dsc);
    dsc.font = font;
    dsc.color = color;
    dsc.text = text;
    dsc.text_local = 1;
    dsc.align = align;
    const int h = lv_font_get_line_height(font);
    // Centred: at least 60 px wide, wider for longer text so it does not wrap.
    int half = 30;
    if (align == LV_TEXT_ALIGN_CENTER) {
        lv_point_t size;
        lv_text_get_size(&size, text, font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
        half = std::max(half, size.x / 2 + 1);
    }
    lv_area_t area{cx - half, cy - h / 2, cx + half, cy + h / 2};
    if (align == LV_TEXT_ALIGN_LEFT) {
        area.x1 = cx;
        area.x2 = cx + 320;
    }
    else if (align == LV_TEXT_ALIGN_RIGHT) {
        area.x1 = cx - 320;
        area.x2 = cx;
    }
    lv_draw_label(layer, &dsc, &area);
}

}  // namespace gnssui::draw
