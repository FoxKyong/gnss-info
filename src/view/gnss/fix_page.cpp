/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "gnss/fix_page.h"

#include "gnss_viewmodel.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>

namespace gnssui {
namespace {

constexpr int kTop = 2;
constexpr int kRowHeight = 16;
constexpr int kLeftX = 4;
constexpr int kLeftWidth = 150;
constexpr int kRightX = 164;
constexpr int kRightWidth = 152;
constexpr int kSplitX = 158;

// DOP rows show a small bar under the value: full width = DOP 20.
constexpr double kDopBarMax = 20.0;
constexpr int kDopBarWidth = 28;

std::string seconds_text(double seconds) {
    char text[24];
    if (seconds < 60.0) {
        std::snprintf(text, sizeof(text), "%.1f s", seconds);
    }
    else {
        return model::format_duration_ms(static_cast<uint64_t>(seconds * 1000.0));
    }
    return text;
}

lv_color_t dop_color(const Colors& c, double dop) {
    return dop <= 2.0 ? c.good : (dop <= 5.0 ? c.text : (dop <= 10.0 ? c.warn : c.bad));
}

}  // namespace

void FixPage::build(lv_obj_t* parent, UiContext& ui) {
    static constexpr const char* kLeft[kRows] = {"Fix", "Quality", "Mode", "Status",
                                                 "Sats (GGA)", "TTFF", "Fix age", "DGPS"};
    static constexpr const char* kRight[kRows] = {"PDOP", "HDOP", "VDOP", "Alt MSL",
                                                  "Geoid N", "Alt ellips.", "σ lat/lon", "σ alt"};
    for (size_t i = 0; i < kRows; ++i) {
        const int y = kTop + static_cast<int>(i) * kRowHeight;
        for (int side = 0; side < 2; ++side) {
            auto& row = side == 0 ? left_[i] : right_[i];
            const int x = side == 0 ? kLeftX : kRightX;
            const int w = side == 0 ? kLeftWidth : kRightWidth;
            row.label = make_label(parent, ui.fonts.body, ui.colors.label, side == 0 ? kLeft[i] : kRight[i]);
            lv_obj_set_pos(row.label, x, y);
            row.value = make_label(parent, ui.fonts.body, ui.colors.text, model::kUnknown);
            lv_obj_set_width(row.value, w);
            lv_obj_set_style_text_align(row.value, LV_TEXT_ALIGN_RIGHT, 0);
            lv_obj_set_pos(row.value, x, y);
        }
    }
    for (size_t i = 0; i < dop_bars_.size(); ++i) {
        // Track + fill drawn as two boxes between the label and the value.
        const int y = kTop + static_cast<int>(i) * kRowHeight + 7;
        auto* track = make_box(parent, kRightX + 38, y, kDopBarWidth, 3);
        lv_obj_set_style_bg_color(track, ui.colors.grid, 0);
        lv_obj_set_style_bg_opa(track, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(track, 1, 0);
        dop_bars_[i] = make_box(parent, kRightX + 38, y, 0, 3);
        lv_obj_set_style_bg_opa(dop_bars_[i], LV_OPA_COVER, 0);
        lv_obj_set_style_radius(dop_bars_[i], 1, 0);
    }
    auto* sep = make_box(parent, kSplitX, kTop, 1, kRows * kRowHeight - 2);
    lv_obj_set_style_bg_color(sep, ui.colors.grid, 0);
    lv_obj_set_style_bg_opa(sep, LV_OPA_COVER, 0);
    update(ui);
}

void FixPage::update(UiContext& ui) {
    const auto& s = ui.gnss.state();
    const auto& c = ui.colors;
    const bool receiving = ui.gnss.data_state() == viewmodel::DataState::Receiving;
    const uint64_t now = ui.gnss.now_ms();
    const lv_color_t live = receiving ? c.text : c.text_dim;

    // --- left: fix state ---
    // The label is "3D"/"2D" for plain fixes; DGPS/RTK/EST also show the GSA dimension.
    std::string fix = s.fix_label();
    if (fix != "3D" && fix != "2D" && s.fix_mode >= 2) {
        fix += s.fix_mode == 3 ? " (3D)" : " (2D)";
    }
    set_text(left_[0].value, fix);
    set_text_color(left_[0].value, s.has_fix() ? (s.fix_mode == 2 ? c.warn : c.good)
                                               : (s.position_valid ? c.warn : c.bad));
    set_text(left_[1].value, model::fix_quality_name(s.quality));
    set_text(left_[2].value, model::mode_indicator_name(s.mode_indicator));

    std::string status = s.rmc_status == 'A' ? "valid" : "warning";
    switch (s.nav_status) {
        case 'S': status += ", safe"; break;
        case 'C': status += ", caution"; break;
        case 'U': status += ", unsafe"; break;
        default: break;
    }
    set_text(left_[3].value, status);
    set_text_color(left_[3].value, receiving ? (s.rmc_status == 'A' ? c.text : c.warn) : c.text_dim);

    set_text(left_[4].value, std::to_string(s.sats_used_gga));

    const auto start = ui.gnss.start_ms();
    if (s.stats.first_fix_ms != 0) {
        set_text(left_[5].value, seconds_text(static_cast<double>(s.stats.first_fix_ms - start) / 1000.0));
        set_text_color(left_[5].value, c.text);
    }
    else {
        // Still searching: "> elapsed" dimmed (the CJK font draws "…" centred, as "···").
        set_text(left_[5].value, "> " + seconds_text(static_cast<double>(now - start) / 1000.0));
        set_text_color(left_[5].value, c.text_dim);
    }

    if (s.last_fix_ms != 0) {
        const double age = static_cast<double>(now - s.last_fix_ms) / 1000.0;
        set_text(left_[6].value, seconds_text(age));
        set_text_color(left_[6].value, age < 2.0 ? c.good : (age < 10.0 ? c.warn : c.bad));
    }
    else {
        set_text(left_[6].value, "never");
        set_text_color(left_[6].value, c.text_dim);
    }

    if (!std::isnan(s.dgps_age_s) || s.dgps_station >= 0) {
        char text[32];
        std::snprintf(text, sizeof(text), "%s s, stn %d", model::format_number(s.dgps_age_s, 0).c_str(),
                      s.dgps_station);
        set_text(left_[7].value, text);
    }
    else {
        set_text(left_[7].value, "none");
    }
    for (size_t i = 1; i < kRows; ++i) {
        if (i != 3 && i != 5 && i != 6) {
            set_text_color(left_[i].value, live);
        }
    }

    // --- right: DOP, altitude references, accuracy ---
    const double dops[3] = {s.pdop, s.hdop, s.vdop};
    const bool dop_meaningful = receiving && s.fix_mode >= 2;
    for (int i = 0; i < 3; ++i) {
        const double d = dops[i];
        const bool ok = dop_meaningful && !std::isnan(d);
        char text[32];
        if (ok) {
            std::snprintf(text, sizeof(text), "%.1f %s", d, model::dop_rating(d));
        }
        set_text(right_[i].value, ok ? std::string(text) : std::string(model::kUnknown));
        set_text_color(right_[i].value, ok ? dop_color(c, d) : c.text_dim);
        const int w = ok ? std::clamp(static_cast<int>(std::lround(d / kDopBarMax * kDopBarWidth)), 1, kDopBarWidth) : 0;
        lv_obj_set_width(dop_bars_[i], w);
        lv_obj_set_style_bg_color(dop_bars_[i], ok ? dop_color(c, d) : c.grid, 0);
    }

    set_text(right_[3].value, model::format_number(s.altitude_msl, 1, " m"));
    set_text(right_[4].value, model::format_number(s.geoid_separation, 1, " m"));
    const double ellipsoidal = s.altitude_msl + s.geoid_separation;  // NaN propagates
    set_text(right_[5].value, model::format_number(ellipsoidal, 1, " m"));

    if (!std::isnan(s.sigma_lat_m) && !std::isnan(s.sigma_lon_m)) {
        char text[32];
        std::snprintf(text, sizeof(text), "%.1f / %.1f m", s.sigma_lat_m, s.sigma_lon_m);
        set_text(right_[6].value, text);
    }
    else {
        set_text(right_[6].value, "no GST");
    }
    set_text(right_[7].value, std::isnan(s.sigma_alt_m) ? std::string("no GST")
                                                        : model::format_number(s.sigma_alt_m, 1, " m"));
    const lv_color_t position_color = receiving && s.position_valid ? (s.has_fix() ? c.text : c.warn) : c.text_dim;
    for (size_t i = 3; i < kRows; ++i) {
        set_text_color(right_[i].value, i >= 6 && std::isnan(s.sigma_lat_m) ? c.text_dim : position_color);
    }
}

}  // namespace gnssui
