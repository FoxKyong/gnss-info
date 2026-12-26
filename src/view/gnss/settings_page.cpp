/*
 * SPDX-License-Identifier: MIT
 */

#include "gnss/settings_page.h"

#include "base_viewmodel.h"
#include "gnss_format.h"
#include "gnss_viewmodel.h"
#include "receiver_config.h"

#include <cstdio>
#include <cstdlib>
#include <string>

#ifndef APP_VERSION
#define APP_VERSION "?"
#endif

namespace gnssui {
namespace {

constexpr int kRowHeight = 15;  // 7 visible rows and 2 info lines in 132 px
constexpr int kVisibleRows = 7;
constexpr int kScrollbar = 5;
constexpr int kTop = 2;
constexpr int kMargin = 4;

constexpr const char* kLabels[SettingsPage::kRows] = {
    "Theme", "Start page", "Speed unit", "Coordinates", "Sky PRN labels",
    "Receiver", "Baud rate", "Satellite output", "Track files"};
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

std::string receiver_text(const ViewSettings& s) {
    if (s.receiver == "cap") return "Cap";
    if (s.receiver == "grove") return "Grove";
    if (s.receiver == "usb") return "USB";
    // A path: whole when it fits next to the label, else its end.
    constexpr size_t kMaxPath = 28;
    return s.receiver.size() <= kMaxPath ? s.receiver
                                         : "..." + s.receiver.substr(s.receiver.size() - (kMaxPath - 3));
}

// "Auto", with the rate once it is known.
std::string baud_text(const UiContext& ui) {
    if (ui.settings.baud != 0) {
        return std::to_string(ui.settings.baud);
    }
    const auto& status = ui.gnss.source_status();
    if (ui.gnss.source_change_pending() || status.baud_searching) {
        return "Auto";
    }
    return "Auto (" + std::to_string(status.baud) + ")";
}

}  // namespace

void SettingsPage::build(lv_obj_t* parent, UiContext& ui) {
    const auto& c = ui.colors;
    list_ = make_box(parent, kMargin, kTop, kWidth - 2 * kMargin, kVisibleRows * kRowHeight);
    lv_obj_add_flag(list_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(list_, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(list_, LV_SCROLLBAR_MODE_ON);
    lv_obj_set_style_width(list_, 3, LV_PART_SCROLLBAR);
    lv_obj_set_style_radius(list_, 1, LV_PART_SCROLLBAR);
    lv_obj_set_style_bg_color(list_, c.label, LV_PART_SCROLLBAR);
    lv_obj_set_style_bg_opa(list_, LV_OPA_COVER, LV_PART_SCROLLBAR);
    for (int i = 0; i < kRows; ++i) {
        auto& row = rows_[i];
        row.box = make_box(list_, 0, i * kRowHeight, kWidth - 2 * kMargin - kScrollbar, kRowHeight);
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
    const int info_top = kTop + kVisibleRows * kRowHeight + 3;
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
    if (row >= 0 && row < kRows) {
        lv_obj_update_layout(list_);
        lv_obj_scroll_to_view(rows_[row].box, LV_ANIM_OFF);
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
    if (s.source_fixed) {
        set_text(rows_[Receiver].value, ui.gnss.is_replay() ? "Replay" : "Set by environment");
        set_text(rows_[BaudRate].value, ui.gnss.is_replay() ? "-" : std::to_string(ui.gnss.source_status().baud));
    }
    else {
        set_text(rows_[Receiver].value, receiver_text(s));
        set_text(rows_[BaudRate].value, baud_text(ui));
    }
    set_text(rows_[SatelliteOutput].value, s.auto_satellite_output ? "Auto" : "Off");
    set_text(rows_[TrackFiles].value, s.record_nmea ? "GPX + NMEA" : "GPX");
    mark_selection(ui);

    // "/dev/ttyS0 @ 115200" -> "ttyS0 @ 115200", "replay: /a/b.nmea" -> "replay: b.nmea"
    std::string source = ui.gnss.source_change_pending() ? "switching..." : ui.gnss.source_status().description;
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
        case Receiver:
            if (s.source_fixed) {
                return;
            }
            if (s.receiver == "cap") s.receiver = "grove";
            else if (s.receiver == "grove") s.receiver = "usb";
            else if (s.receiver == "usb" && !s.receiver_path.empty()) s.receiver = s.receiver_path;
            else s.receiver = "cap";
            ui.gnss.change_source(platform::make_source_config(s.receiver, s.baud));
            break;
        case BaudRate: {
            if (s.source_fixed) {
                return;
            }
            // Auto, then every rate upwards.
            int next = platform::kBaudRates.front();
            for (size_t i = 0; i < platform::kBaudRates.size(); ++i) {
                if (platform::kBaudRates[i] == s.baud) {
                    next = i + 1 < platform::kBaudRates.size() ? platform::kBaudRates[i + 1] : 0;
                }
            }
            s.baud = next;
            ui.gnss.change_source(platform::make_source_config(s.receiver, s.baud));
            break;
        }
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
