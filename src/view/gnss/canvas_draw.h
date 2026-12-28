/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Small wrappers around LVGL layer drawing, used on canvases.
 */

#pragma once

#include "lvgl.h"

namespace gnssui::draw {

void circle(lv_layer_t* layer, int cx, int cy, int r, lv_color_t color, int width);
void line(lv_layer_t* layer, int x1, int y1, int x2, int y2, lv_color_t color, int width,
          lv_opa_t opa = LV_OPA_COVER, int dash = 0);
void dot(lv_layer_t* layer, int cx, int cy, int r, lv_color_t color, lv_opa_t fill_opa, int border);
void rect(lv_layer_t* layer, int x1, int y1, int x2, int y2, lv_color_t color, lv_opa_t fill_opa,
          int border = 0, lv_opa_t border_opa = LV_OPA_COVER);
// Text centred on (cx, cy) unless align is LEFT/RIGHT (then cx is the left/right edge).
void text(lv_layer_t* layer, const lv_font_t* font, lv_color_t color, int cx, int cy, const char* text,
          lv_text_align_t align = LV_TEXT_ALIGN_CENTER);

}  // namespace gnssui::draw
