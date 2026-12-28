/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "gnss/time_page.h"

#include "gnss_geo.h"
#include "gnss_viewmodel.h"

#include <cmath>
#include <cstdio>
#include <ctime>
#include <string>

namespace gnssui {
namespace {

constexpr int kHalf = kWidth / 2;
constexpr int kRowsTop = 68;
constexpr int kRowHeight = 16;

const char* kWeekdays[7] = {"Mon", "Tue", "Wed", "Thu", "Fri", "Sat", "Sun"};

int weekday_monday0(int64_t days_since_epoch) {
    return static_cast<int>(((days_since_epoch % 7) + 7 + 3) % 7);  // 1970-01-01 was a Thursday
}

}  // namespace

void TimePage::build(lv_obj_t* parent, UiContext& ui) {
    const auto& c = ui.colors;
    auto clock_column = [&](int x, lv_obj_t*& title, lv_obj_t*& clock, lv_obj_t*& date, const char* text) {
        title = make_label(parent, ui.fonts.small, c.label, text);
        lv_obj_set_pos(title, x + 4, 1);
        clock = make_label(parent, ui.fonts.huge, c.text, "--:--:--");
        lv_obj_set_pos(clock, x + 4, 11);
        date = make_label(parent, ui.fonts.body, c.text, model::kUnknown);
        lv_obj_set_pos(date, x + 4, 47);
    };
    clock_column(0, utc_title_, utc_clock_, utc_date_, "UTC (GNSS)");
    clock_column(kHalf, local_title_, local_clock_, local_date_, "LOCAL");
    make_vline(parent, ui, kHalf - 3, 2, 60);
    make_hline(parent, ui, 2, kRowsTop - 3, kWidth - 4);

    static constexpr const char* kLeft[kRows] = {"Day of year", "ISO week", "GPS week", "GPS TOW"};
    static constexpr const char* kRight[kRows] = {"Unix", "GPS − UTC", "Sys − GNSS", "ZDA zone"};
    for (size_t i = 0; i < kRows; ++i) {
        const int y = kRowsTop + static_cast<int>(i) * kRowHeight;
        left_[i] = make_info_row(parent, ui, 4, y, kHalf - 12, kLeft[i]);
        right_[i] = make_info_row(parent, ui, kHalf + 2, y, kHalf - 6, kRight[i]);
    }
    make_vline(parent, ui, kHalf - 3, kRowsTop, kRows * kRowHeight - 2);
    update(ui);
}

void TimePage::update(UiContext& ui) {
    const auto& s = ui.gnss.state();
    const auto& c = ui.colors;
    const bool receiving = ui.gnss.data_state() == viewmodel::DataState::Receiving;
    const bool have_time = s.time_valid && s.date_valid;
    const lv_color_t live = receiving ? c.text : c.text_dim;

    for (auto* obj : {utc_clock_, utc_date_, local_clock_, local_date_}) {
        set_text_color(obj, live);
    }
    for (auto& row : left_) set_text_color(row.value, live);
    for (size_t i = 0; i < 2; ++i) set_text_color(right_[i].value, live);

    if (!have_time) {
        set_text(utc_clock_, s.time_valid ? model::format_hms(s.hour, s.minute, s.second) : "--:--:--");
        set_text(utc_date_, model::kUnknown);
        set_text(local_clock_, "--:--:--");
        set_text(local_date_, model::kUnknown);
        set_text(local_title_, "LOCAL");
        for (auto& row : left_) set_text(row.value, model::kUnknown);
        set_text(right_[0].value, model::kUnknown);
    }
    else {
        const int64_t days = model::days_from_civil(s.year, s.month, s.day);
        const int whole = static_cast<int>(std::floor(s.second));
        char text[48];
        std::snprintf(text, sizeof(text), "%02d:%02d:%02d", s.hour, s.minute, whole);
        set_text(utc_clock_, text);
        std::snprintf(text, sizeof(text), "%s %04d-%02d-%02d", kWeekdays[weekday_monday0(days)], s.year, s.month, s.day);
        set_text(utc_date_, text);

        // Local time: the GNSS UTC instant in the device's time zone (TZ / /etc/localtime).
        const std::time_t unix_time = static_cast<std::time_t>(days * 86400 + s.hour * 3600 + s.minute * 60 + whole);
        std::tm local{};
        localtime_r(&unix_time, &local);
        std::strftime(text, sizeof(text), "%H:%M:%S", &local);
        set_text(local_clock_, text);
        std::strftime(text, sizeof(text), "%a %Y-%m-%d", &local);
        set_text(local_date_, text);
        char zone[24];
        std::strftime(zone, sizeof(zone), "%Z %z", &local);
        set_text(local_title_, std::string("LOCAL ") + zone);

        set_text(left_[0].value, std::to_string(model::day_of_year(s.year, s.month, s.day)));
        set_text(left_[1].value, std::to_string(model::iso_week(s.year, s.month, s.day)));
        const auto gps = model::gps_time_from_utc(s.year, s.month, s.day, s.hour, s.minute, s.second);
        std::snprintf(text, sizeof(text), "%d (%d)", gps.week, gps.week % 1024);
        set_text(left_[2].value, text);
        std::snprintf(text, sizeof(text), "%.0f s", gps.time_of_week);
        set_text(left_[3].value, text);
        set_text(right_[0].value, std::to_string(static_cast<long long>(unix_time)));
    }
    set_text(right_[1].value, std::to_string(model::kGpsUtcLeapSeconds) + " s");

    // System clock vs GNSS: positive = system ahead. Includes NMEA output delay.
    const double offset = ui.gnss.clock_offset_s();
    if (ui.gnss.is_replay()) {
        set_text(right_[2].value, "replay");
        set_text_color(right_[2].value, c.text_dim);
    }
    else if (std::isnan(offset)) {
        set_text(right_[2].value, "wait fix");
        set_text_color(right_[2].value, c.text_dim);
    }
    else {
        char text[24];
        if (std::fabs(offset) < 100.0) {
            std::snprintf(text, sizeof(text), "%+.2f s", offset);
        }
        else {
            std::snprintf(text, sizeof(text), "%+.0f s", offset);
        }
        set_text(right_[2].value, text);
        const double a = std::fabs(offset);
        set_text_color(right_[2].value, a < 1.0 ? c.good : (a < 10.0 ? c.warn : c.bad));
    }

    if (s.zda_seen) {
        char text[16];
        std::snprintf(text, sizeof(text), "%+03d:%02d", s.zda_zone_hours, std::abs(s.zda_zone_minutes));
        set_text(right_[3].value, text);
    }
    else {
        set_text(right_[3].value, "no ZDA");
    }
    set_text_color(right_[3].value, live);
}

}  // namespace gnssui
