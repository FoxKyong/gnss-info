/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "gnss/overview_page.h"

#include "gnss_viewmodel.h"

#include <cmath>
#include <cstdio>
#include <string>

namespace gnssui {
namespace {

constexpr int kRowHeight = 16;
constexpr int kTop = 2;
constexpr int kSkySize = 128;

constexpr std::array<model::GnssSystem, 5> kSystemRows = {
    model::GnssSystem::Gps, model::GnssSystem::Glonass, model::GnssSystem::Galileo,
    model::GnssSystem::BeiDou, model::GnssSystem::Qzss};

std::string used_of_view(int used, int view) {
    char text[16];
    std::snprintf(text, sizeof(text), "%d/%d", used, view);
    return text;
}

}  // namespace

OverviewPage::Row OverviewPage::make_row(lv_obj_t* parent, const UiContext& ui, int x, int y,
                                         int width, const char* label) {
    Row row;
    row.label = make_label(parent, ui.fonts.body, ui.colors.label, label);
    lv_obj_set_pos(row.label, x, y);
    row.value = make_label(parent, ui.fonts.body, ui.colors.text, model::kUnknown);
    lv_obj_set_width(row.value, width);
    lv_obj_set_style_text_align(row.value, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_pos(row.value, x, y);
    return row;
}

void OverviewPage::build(lv_obj_t* parent, UiContext& ui) {
    static constexpr const char* kLeft[kRows] = {"Lat", "Lon", "Alt", "Speed",
                                                 "Course", "Date", "UTC", "Fix"};
    // Total satellites are in the status bar; the right column has DOP and one row per system.
    static constexpr const char* kRight[kRows] = {"PDOP", "HDOP", "VDOP", "GP",
                                                  "GL",   "GA",   "BD",   "QZ"};
    for (size_t i = 0; i < kRows; ++i) {
        const int y = kTop + static_cast<int>(i) * kRowHeight;
        left_[i] = make_row(parent, ui, 4, y, 120, kLeft[i]);
        right_[i] = make_row(parent, ui, 130, y, 60, kRight[i]);
    }
    for (size_t i = 0; i < kSystemRows.size(); ++i) {
        set_text_color(right_[3 + i].label, system_color(ui, kSystemRows[i]));
    }

    // Thin separators between the columns.
    auto* sep = make_box(parent, 126, kTop, 1, kRows * kRowHeight - 2);
    lv_obj_set_style_bg_color(sep, ui.colors.grid, 0);
    lv_obj_set_style_bg_opa(sep, LV_OPA_COVER, 0);

    coordinate_format_ = ui.settings.coordinate_format;
    sky_ = std::make_unique<SkyPlot>(parent, kWidth - kSkySize, (kContentHeight - kSkySize) / 2,
                                     kSkySize, SkyPlot::Options{ui.settings.sky_show_prn, true, 3});
    update(ui);
}

void OverviewPage::update(UiContext& ui) {
    const auto& s = ui.gnss.state();
    const auto& c = ui.colors;
    const bool receiving = ui.gnss.data_state() == viewmodel::DataState::Receiving;
    const bool fresh_position = receiving && s.position_valid;
    const lv_color_t position_color = !fresh_position ? c.text_dim : (s.has_fix() ? c.text : c.warn);

    // Position: keep the last known values visible but dimmed when the fix is lost.
    set_text(left_[0].value, model::format_latitude(s.latitude, coordinate_format_));
    set_text(left_[1].value, model::format_longitude(s.longitude, coordinate_format_));
    set_text(left_[2].value, model::format_number(s.altitude_msl, 1, " m"));
    for (int i = 0; i < 3; ++i) {
        set_text_color(left_[i].value, position_color);
    }

    set_text(left_[3].value, model::format_number(s.speed_kmh, 1, " km/h"));
    // Smoothed, and only while moving: standing still has no direction.
    std::string course = model::kUnknown;
    if (fresh_position && ui.gnss.course_valid()) {
        const double deg = ui.gnss.course_deg();
        char text[24];
        std::snprintf(text, sizeof(text), "%.0f° %s", deg, model::cardinal_16(deg));
        course = text;
    }
    set_text(left_[4].value, course);
    set_text_color(left_[3].value, fresh_position ? c.text : c.text_dim);
    set_text_color(left_[4].value, fresh_position ? c.text : c.text_dim);

    if (s.date_valid) {
        char date[16];
        std::snprintf(date, sizeof(date), "%04d-%02d-%02d", s.year, s.month, s.day);
        set_text(left_[5].value, date);
    }
    else {
        set_text(left_[5].value, model::kUnknown);
    }
    set_text(left_[6].value, s.time_valid ? model::format_hms(s.hour, s.minute, s.second)
                                          : std::string(model::kUnknown));
    set_text_color(left_[5].value, receiving ? c.text : c.text_dim);
    set_text_color(left_[6].value, receiving ? c.text : c.text_dim);

    // Fix: label plus age of the last valid position.
    std::string fix = s.fix_label();
    if (s.last_fix_ms != 0) {
        const double age = static_cast<double>(ui.gnss.now_ms() - s.last_fix_ms) / 1000.0;
        char text[24];
        std::snprintf(text, sizeof(text), age < 10 ? " %.1fs" : " %.0fs", age);
        fix += text;
    }
    set_text(left_[7].value, fix);
    set_text_color(left_[7].value, s.has_fix() ? (s.fix_mode == 2 ? c.warn : c.good)
                                               : (s.position_valid ? c.warn : c.bad));

    // Right column: DOP and satellites per system.
    const double dops[3] = {s.pdop, s.hdop, s.vdop};
    for (int i = 0; i < 3; ++i) {
        const bool meaningful = receiving && s.fix_mode >= 2;
        set_text(right_[i].value, meaningful ? model::format_number(dops[i], 1) : std::string(model::kUnknown));
        lv_color_t color = c.text;
        if (meaningful && !std::isnan(dops[i])) {
            color = dops[i] <= 2.0 ? c.good : (dops[i] <= 5.0 ? c.text : (dops[i] <= 10.0 ? c.warn : c.bad));
        }
        set_text_color(right_[i].value, meaningful ? color : c.text_dim);
    }
    for (size_t i = 0; i < kSystemRows.size(); ++i) {
        const auto sys = kSystemRows[i];
        set_text(right_[3 + i].value, used_of_view(s.satellites_used(sys), s.satellites_in_view(sys)));
        set_text_color(right_[3 + i].value, s.satellites_in_view(sys) ? c.text : c.text_dim);
    }

    if (sky_) {
        sky_->update(ui, s);
    }
}

const char* OverviewPage::key6_label() const {
    return model::coordinate_format_name(coordinate_format_);
}

bool OverviewPage::on_key(uint32_t key, UiContext& ui) {
    if (key == '6') {
        auto& format = ui.settings.coordinate_format;
        switch (format) {
            case model::CoordinateFormat::Decimal: format = model::CoordinateFormat::Dms; break;
            case model::CoordinateFormat::Dms: format = model::CoordinateFormat::Ddm; break;
            case model::CoordinateFormat::Ddm: format = model::CoordinateFormat::Decimal; break;
        }
        coordinate_format_ = format;
        ui.settings_changed();
        update(ui);
        return true;
    }
    if (key == '7') {
        ui.settings.sky_show_prn = !ui.settings.sky_show_prn;
        if (sky_) {
            auto options = sky_->options();
            options.show_prn = ui.settings.sky_show_prn;
            sky_->set_options(options);
        }
        ui.settings_changed();
        update(ui);
        return true;
    }
    return false;
}

}  // namespace gnssui
