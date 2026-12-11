/*
 * SPDX-License-Identifier: MIT
 */

#include "gnss/dashboard_page.h"

#include "gnss_viewmodel.h"

#include <cmath>
#include <cstdio>
#include <string>

namespace gnssui {
namespace {

constexpr int kCols = 3;
constexpr int kGap = 3;
constexpr int kTileW = (kWidth - kGap * (kCols + 1)) / kCols;  // 103
constexpr int kTileH = (kContentHeight - kGap * 3) / 2;         // 61

struct SpeedUnit {
    const char* name;
    double factor;  // from km/h
};
constexpr SpeedUnit kSpeedUnits[] = {{"km/h", 1.0}, {"m/s", 1.0 / 3.6}, {"kn", 1.0 / 1.852}, {"mph", 1.0 / 1.609344}};

lv_color_t dop_color(const Colors& c, double dop) {
    return dop <= 2.0 ? c.good : (dop <= 5.0 ? c.text : (dop <= 10.0 ? c.warn : c.bad));
}

}  // namespace

void DashboardPage::build(lv_obj_t* parent, UiContext& ui) {
    static constexpr const char* kTitles[kTiles] = {"SPEED", "COURSE", "ALTITUDE", "SATELLITES", "HDOP", "FIX"};
    const auto& c = ui.colors;
    for (size_t i = 0; i < kTiles; ++i) {
        const int col = static_cast<int>(i % kCols);
        const int row = static_cast<int>(i / kCols);
        auto& tile = tiles_[i];
        tile.box = make_box(parent, kGap + col * (kTileW + kGap), kGap + row * (kTileH + kGap), kTileW, kTileH);
        lv_obj_set_style_bg_color(tile.box, c.panel, 0);
        lv_obj_set_style_bg_opa(tile.box, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(tile.box, 5, 0);
        lv_obj_set_style_border_color(tile.box, c.grid, 0);
        lv_obj_set_style_border_width(tile.box, 1, 0);

        tile.title = make_label(tile.box, ui.fonts.small, c.label, kTitles[i]);
        lv_obj_set_pos(tile.title, 5, 2);
        tile.value = make_label(tile.box, ui.fonts.huge, c.text, model::kUnknown);
        lv_obj_set_width(tile.value, kTileW - 6);
        lv_obj_set_style_text_align(tile.value, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_pos(tile.value, 3, 12);
        tile.detail = make_label(tile.box, ui.fonts.small, c.text_dim, "");
        lv_obj_set_width(tile.detail, kTileW - 6);
        lv_obj_set_style_text_align(tile.detail, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_pos(tile.detail, 3, kTileH - 15);
    }
    speed_unit_ = ui.settings.speed_unit;
    update(ui);
}

void DashboardPage::update(UiContext& ui) {
    const auto& s = ui.gnss.state();
    const auto& c = ui.colors;
    const bool receiving = ui.gnss.data_state() == viewmodel::DataState::Receiving;
    const bool fix = receiving && s.has_fix();
    const lv_color_t value_color = fix ? c.text : c.text_dim;
    char text[32];

    // Speed.
    const auto& unit = kSpeedUnits[speed_unit_];
    if (!std::isnan(s.speed_kmh)) {
        const double v = s.speed_kmh * unit.factor;
        std::snprintf(text, sizeof(text), v < 100.0 ? "%.1f" : "%.0f", v);
        set_text(tiles_[0].value, text);
    }
    else {
        set_text(tiles_[0].value, model::kUnknown);
    }
    const double max_kmh = ui.gnss.trip().stats().max_speed_kmh;
    std::snprintf(text, sizeof(text), "%s  max %.1f", unit.name, max_kmh * unit.factor);
    set_text(tiles_[0].detail, text);

    // Course: meaningless when standing still.
    const bool moving = fix && !std::isnan(s.speed_kmh) && s.speed_kmh >= 2.0 && !std::isnan(s.course_deg);
    if (moving) {
        std::snprintf(text, sizeof(text), "%.0f°", s.course_deg);
        set_text(tiles_[1].value, text);
        set_text(tiles_[1].detail, model::cardinal_16(s.course_deg));
    }
    else {
        set_text(tiles_[1].value, model::kUnknown);
        set_text(tiles_[1].detail, fix ? "not moving" : "");
    }

    // Altitude above mean sea level.
    if (!std::isnan(s.altitude_msl)) {
        std::snprintf(text, sizeof(text), "%.0f", s.altitude_msl);
        set_text(tiles_[2].value, text);
    }
    else {
        set_text(tiles_[2].value, model::kUnknown);
    }
    set_text(tiles_[2].detail, "m MSL");

    // Satellites used / in view.
    std::snprintf(text, sizeof(text), "%d", s.satellites_used());
    set_text(tiles_[3].value, text);
    if (ui.gnss.satellite_sentences_missing()) {
        set_text(tiles_[3].detail, "used, view unknown");
    }
    else {
        std::snprintf(text, sizeof(text), "used of %d in view", s.satellites_in_view());
        set_text(tiles_[3].detail, text);
    }

    // HDOP with its rating.
    if (fix && !std::isnan(s.hdop)) {
        std::snprintf(text, sizeof(text), "%.1f", s.hdop);
        set_text(tiles_[4].value, text);
        set_text(tiles_[4].detail, model::dop_rating(s.hdop));
        set_text_color(tiles_[4].value, dop_color(c, s.hdop));
    }
    else {
        set_text(tiles_[4].value, model::kUnknown);
        set_text(tiles_[4].detail, "");
        set_text_color(tiles_[4].value, c.text_dim);
    }

    // Fix type and age of the last valid position.
    set_text(tiles_[5].value, receiving ? s.fix_label() : "--");
    set_text_color(tiles_[5].value, s.has_fix() ? (s.fix_mode == 2 ? c.warn : c.good)
                                                : (s.position_valid ? c.warn : c.bad));
    if (s.last_fix_ms != 0) {
        const double age = static_cast<double>(ui.gnss.now_ms() - s.last_fix_ms) / 1000.0;
        std::snprintf(text, sizeof(text), age < 10 ? "age %.1f s" : "age %.0f s", age);
        set_text(tiles_[5].detail, text);
    }
    else {
        set_text(tiles_[5].detail, "no fix yet");
    }

    for (size_t i : {0u, 1u, 2u, 3u}) {
        set_text_color(tiles_[i].value, value_color);
    }
}

const char* DashboardPage::key6_label() const {
    return kSpeedUnits[speed_unit_].name;
}

bool DashboardPage::on_key(uint32_t key, UiContext& ui) {
    if (key != '6') {
        return false;
    }
    speed_unit_ = (speed_unit_ + 1) % 4;
    ui.settings.speed_unit = speed_unit_;
    ui.settings_changed();
    update(ui);
    return true;
}

}  // namespace gnssui
