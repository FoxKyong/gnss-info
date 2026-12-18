/*
 * SPDX-License-Identifier: MIT
 */

#include "gnss/settings_page.h"

#include "base_viewmodel.h"
#include "gnss_format.h"
#include "gnss_viewmodel.h"

#include <cstdio>
#include <cstdlib>
#include <string>

#ifndef APP_VERSION
#define APP_VERSION "?"
#endif

namespace gnssui {
namespace {

constexpr int kRowHeight = 15;  // 7 rows and 2 info lines in 132 px
constexpr int kTop = 2;
constexpr int kMargin = 4;

constexpr const char* kLabels[SettingsPage::kRows] = {
    "Theme", "Start page", "Speed unit", "Coordinates", "Sky PRN labels", "Satellite output", "Track files"};
constexpr const char* kStartPages[] = {"Overview", "Dashboard", "Last used"};
constexpr const char* kSpeedUnits[] = {"km/h", "m/s", "kn", "mph"};

// "/home/pi/.config/x" -> "~/.config/x"
std::string shorten_home(const std::string& path) {
    const char* home = std::getenv("HOME");
    if (home && *home && path.rfind(home, 0) == 0) {
        return "~" + path.substr(std::string(home).size());
    }
    return path;
}

}  // namespace

void SettingsPage::build(lv_obj_t* parent, UiContext& ui) {
    const auto& c = ui.colors;
    for (int i = 0; i < kRows; ++i) {
        auto& row = rows_[i];
        row.box = make_box(parent, kMargin, kTop + i * kRowHeight, kWidth - 2 * kMargin, kRowHeight);
        lv_obj_set_style_radius(row.box, 3, 0);
        lv_obj_set_style_bg_color(row.box, c.panel, 0);
        lv_obj_set_style_bg_opa(row.box, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_color(row.box, c.accent, 0);
        lv_obj_set_style_border_width(row.box, 0, 0);
        row.label = make_label(row.box, ui.fonts.body, c.label, kLabels[i]);
        lv_obj_align(row.label, LV_ALIGN_LEFT_MID, 6, 0);
        row.value = make_label(row.box, ui.fonts.body_bold, c.text, "");
        lv_obj_align(row.value, LV_ALIGN_RIGHT_MID, -6, 0);
    }
    const int info_top = kTop + kRows * kRowHeight + 3;
    make_hline(parent, ui, kMargin, info_top - 2, kWidth - 2 * kMargin);
    for (int i = 0; i < 2; ++i) {
        info_[i] = make_label(parent, ui.fonts.small, c.text_dim, "");
        lv_obj_set_width(info_[i], kWidth - 2 * kMargin - 12);
        lv_label_set_long_mode(info_[i], LV_LABEL_LONG_MODE_CLIP);
        lv_obj_set_pos(info_[i], kMargin + 6, info_top + i * 11);
    }
    selected_ = -1;
    update(ui);
}

void SettingsPage::mark_selection(UiContext& ui) {
    const int row = ui.settings.settings_row;
    if (row == selected_) {
        return;
    }
    for (int i = 0; i < kRows; ++i) {
        const bool on = i == row;
        lv_obj_set_style_bg_opa(rows_[i].box, on ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(rows_[i].box, on ? 1 : 0, 0);
        set_text_color(rows_[i].label, on ? ui.colors.text : ui.colors.label);
        set_text_color(rows_[i].value, on ? ui.colors.accent : ui.colors.text);
    }
    selected_ = row;
}

void SettingsPage::update(UiContext& ui) {
    const auto& s = ui.settings;
    set_text(rows_[Theme].value, ui.base.is_dark_mode() ? "Dark" : "Light");
    set_text(rows_[StartPage].value, kStartPages[s.start_page % 3]);
    set_text(rows_[SpeedUnit].value, kSpeedUnits[s.speed_unit % 4]);
    set_text(rows_[Coordinates].value, model::coordinate_format_name(s.coordinate_format));
    set_text(rows_[SkyPrn].value, s.sky_show_prn ? "On" : "Off");
    set_text(rows_[SatelliteOutput].value, s.auto_satellite_output ? "Auto" : "Off");
    set_text(rows_[TrackFiles].value, s.record_nmea ? "GPX + NMEA" : "GPX");
    mark_selection(ui);

    // "/dev/ttyS0 @ 115200" -> "ttyS0 @ 115200", "replay: /a/b.nmea" -> "replay: b.nmea"
    std::string source = ui.gnss.source_status().description;
    const auto slash = source.rfind('/');
    if (slash != std::string::npos) {
        const auto prefix_end = source.rfind(' ', slash);
        source = (prefix_end == std::string::npos ? "" : source.substr(0, prefix_end + 1)) + source.substr(slash + 1);
    }
    char text[160];
    std::snprintf(text, sizeof(text), "Version %s   %s   PCAS sent %d", APP_VERSION, source.c_str(),
                  ui.gnss.satellite_requests_sent());
    set_text(info_[0], text);
    set_text(info_[1], "Config " + (ui.config_path.empty() ? std::string("not saved") : shorten_home(ui.config_path)));
}

void SettingsPage::change(int row, UiContext& ui) {
    auto& s = ui.settings;
    switch (row) {
        case Theme:
            // Same as key 8; the rebuild recreates this page with the row kept.
            ui.base.toggle_dark_mode();
            if (ui.rebuild) {
                ui.rebuild();
            }
            return;  // saved by the app's dark mode observer
        case StartPage:
            s.start_page = (s.start_page + 1) % 3;
            break;
        case SpeedUnit:
            s.speed_unit = (s.speed_unit + 1) % 4;
            break;
        case Coordinates:
            switch (s.coordinate_format) {
                case model::CoordinateFormat::Decimal: s.coordinate_format = model::CoordinateFormat::Dms; break;
                case model::CoordinateFormat::Dms: s.coordinate_format = model::CoordinateFormat::Ddm; break;
                case model::CoordinateFormat::Ddm: s.coordinate_format = model::CoordinateFormat::Decimal; break;
            }
            break;
        case SkyPrn:
            s.sky_show_prn = !s.sky_show_prn;
            break;
        case SatelliteOutput:
            s.auto_satellite_output = !s.auto_satellite_output;
            ui.gnss.set_auto_satellite_output(s.auto_satellite_output);
            break;
        case TrackFiles:
            s.record_nmea = !s.record_nmea;
            ui.gnss.set_record_nmea(s.record_nmea);
            break;
        default:
            return;
    }
    ui.settings_changed();
    update(ui);
}

bool SettingsPage::on_key(uint32_t key, UiContext& ui) {
    if (key == '6' || key == LV_KEY_DOWN) {
        ui.settings.settings_row = (ui.settings.settings_row + 1) % kRows;
        update(ui);
        return true;
    }
    if (key == LV_KEY_UP) {
        ui.settings.settings_row = (ui.settings.settings_row + kRows - 1) % kRows;
        update(ui);
        return true;
    }
    if (key == '7' || key == LV_KEY_ENTER) {
        change(ui.settings.settings_row, ui);
        return true;
    }
    return false;
}

}  // namespace gnssui
