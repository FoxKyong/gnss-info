/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "gnss/ui_kit.h"

#include "asset_manager.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace gnssui {

Colors make_colors(bool dark) {
    Colors c{};
    if (dark) {
        c.background = lv_color_hex(0x0b0e12);
        c.panel = lv_color_hex(0x161b22);
        c.grid = lv_color_hex(0x2b333d);
        c.text = lv_color_hex(0xe8ebef);
        c.text_dim = lv_color_hex(0x6e7883);
        c.label = lv_color_hex(0x8d98a5);
        c.accent = lv_color_hex(0x63e2b7);
        c.good = lv_color_hex(0x4cd07d);
        c.warn = lv_color_hex(0xf2c97d);
        c.bad = lv_color_hex(0xe86a6a);
        c.badge_text = lv_color_hex(0x0b0e12);
        c.systems = {
            lv_color_hex(0x5ab4ff),  // GPS
            lv_color_hex(0xff7a7a),  // GLONASS
            lv_color_hex(0xb48cff),  // Galileo
            lv_color_hex(0xffc04d),  // BeiDou
            lv_color_hex(0x4dd0c4),  // QZSS
            lv_color_hex(0xff9ad5),  // NavIC
            lv_color_hex(0xa0a8b2),  // SBAS
            lv_color_hex(0x777777),  // unknown
        };
    }
    else {
        c.background = lv_color_hex(0xf6f7f9);
        c.panel = lv_color_hex(0xffffff);
        c.grid = lv_color_hex(0xd5dae0);
        c.text = lv_color_hex(0x1b1f24);
        c.text_dim = lv_color_hex(0x8a939d);
        c.label = lv_color_hex(0x5d6773);
        c.accent = lv_color_hex(0x13895f);
        c.good = lv_color_hex(0x1f9d55);
        c.warn = lv_color_hex(0xc28a12);
        c.bad = lv_color_hex(0xc93c3c);
        c.badge_text = lv_color_hex(0xffffff);
        c.systems = {
            lv_color_hex(0x1f6fd1),
            lv_color_hex(0xd43c3c),
            lv_color_hex(0x7b4fd6),
            lv_color_hex(0xc98400),
            lv_color_hex(0x0f9488),
            lv_color_hex(0xc2408f),
            lv_color_hex(0x6b7480),
            lv_color_hex(0x888888),
        };
    }
    return c;
}

Fonts load_fonts(app::AssetManager& assets) {
    using W = app::StandardFontWeight;
    auto pick = [](lv_font_t* loaded, const lv_font_t* fallback) -> const lv_font_t* {
        return loaded ? loaded : fallback;
    };
    Fonts f;
    f.small = pick(assets.load_standard_font(10, W::Regular), &lv_font_montserrat_10);
    f.body = pick(assets.load_standard_font(12, W::Regular), &lv_font_montserrat_12);
    f.body_bold = pick(assets.load_standard_font(12, W::Bold), &lv_font_montserrat_12);
    f.title = pick(assets.load_standard_font(14, W::Bold), &lv_font_montserrat_14);
    f.big = pick(assets.load_standard_font(20, W::Bold), &lv_font_montserrat_20);
    f.huge = pick(assets.load_standard_font(30, W::Bold), &lv_font_montserrat_28);
    f.mono = pick(assets.load_mono_font(10), &lv_font_montserrat_10);
    f.map_small = pick(assets.load_map_font(9), f.mono);
    f.map = pick(assets.load_map_font(11), f.mono);
    return f;
}

lv_color_t system_color(const UiContext& ui, model::GnssSystem system) {
    return ui.colors.systems[static_cast<size_t>(system)];
}

lv_obj_t* make_box(lv_obj_t* parent, int x, int y, int w, int h) {
    auto* box = lv_obj_create(parent);
    lv_obj_remove_style_all(box);
    lv_obj_set_pos(box, x, y);
    lv_obj_set_size(box, w, h);
    lv_obj_clear_flag(box, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(box, LV_OBJ_FLAG_CLICKABLE);
    return box;
}

lv_obj_t* make_label(lv_obj_t* parent, const lv_font_t* font, lv_color_t color, const char* text) {
    auto* label = lv_label_create(parent);
    lv_obj_set_style_text_font(label, font, 0);
    lv_obj_set_style_text_color(label, color, 0);
    lv_label_set_text(label, text);
    return label;
}

void set_text(lv_obj_t* label, const std::string& text) {
    if (!label) {
        return;
    }
    const char* current = lv_label_get_text(label);
    if (current && std::strcmp(current, text.c_str()) == 0) {
        return;
    }
    lv_label_set_text(label, text.c_str());
}

void set_text_color(lv_obj_t* label, lv_color_t color) {
    if (!label) {
        return;
    }
    const lv_color_t current = lv_obj_get_style_text_color(label, LV_PART_MAIN);
    if (lv_color_eq(current, color)) {
        return;
    }
    lv_obj_set_style_text_color(label, color, 0);
}

InfoRow make_info_row(lv_obj_t* parent, const UiContext& ui, int x, int y, int width, const char* label) {
    InfoRow row;
    row.label = make_label(parent, ui.fonts.body, ui.colors.label, label);
    lv_obj_set_pos(row.label, x, y);
    row.value = make_label(parent, ui.fonts.body, ui.colors.text, model::kUnknown);
    lv_obj_set_width(row.value, width);
    lv_obj_set_style_text_align(row.value, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_pos(row.value, x, y);
    return row;
}

lv_obj_t* make_vline(lv_obj_t* parent, const UiContext& ui, int x, int y, int height) {
    auto* line = make_box(parent, x, y, 1, height);
    lv_obj_set_style_bg_color(line, ui.colors.grid, 0);
    lv_obj_set_style_bg_opa(line, LV_OPA_COVER, 0);
    return line;
}

lv_obj_t* make_hline(lv_obj_t* parent, const UiContext& ui, int x, int y, int width) {
    auto* line = make_box(parent, x, y, width, 1);
    lv_obj_set_style_bg_color(line, ui.colors.grid, 0);
    lv_obj_set_style_bg_opa(line, LV_OPA_COVER, 0);
    return line;
}

std::string shorten_home(const std::string& path) {
    const char* home = std::getenv("HOME");
    if (home && *home && path.rfind(home, 0) == 0) {
        return "~" + path.substr(std::string(home).size());
    }
    return path;
}

std::string format_distance(double metres) {
    if (std::isnan(metres)) {
        return model::kUnknown;
    }
    char text[32];
    if (metres < 10000.0) {
        std::snprintf(text, sizeof(text), "%.0f m", metres);
    }
    else if (metres < 100000.0) {
        std::snprintf(text, sizeof(text), "%.2f km", metres / 1000.0);
    }
    else {
        std::snprintf(text, sizeof(text), "%.1f km", metres / 1000.0);
    }
    return text;
}

}  // namespace gnssui
