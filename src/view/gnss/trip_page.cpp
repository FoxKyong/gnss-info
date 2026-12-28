/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "gnss/trip_page.h"

#include "gnss_geo.h"
#include "gnss_viewmodel.h"

#include <cmath>
#include <cstdio>
#include <string>

namespace gnssui {
namespace {

constexpr int kTop = 2;
constexpr int kRowHeight = 16;
constexpr int kSplitX = 160;

std::string speed_text(double kmh) {
    return model::format_number(kmh, 1, " km/h");
}

std::string metres_text(double m) {
    return model::format_number(m, 0, " m");
}

}  // namespace

void TripPage::build(lv_obj_t* parent, UiContext& ui) {
    static constexpr const char* kLeft[kRows] = {"Distance", "Speed", "Avg moving", "Max speed",
                                                 "Moving", "Elapsed", "Used/skip", "Track"};
    static constexpr const char* kRight[kRows] = {"Ascent", "Descent", "Alt min", "Alt max",
                                                  "To start", "Bearing", "Max away", "Avg total"};
    for (size_t i = 0; i < kRows; ++i) {
        const int y = kTop + static_cast<int>(i) * kRowHeight;
        left_[i] = make_info_row(parent, ui, 4, y, kSplitX - 10, kLeft[i]);
        right_[i] = make_info_row(parent, ui, kSplitX + 4, y, kWidth - kSplitX - 8, kRight[i]);
    }
    make_vline(parent, ui, kSplitX - 2, kTop, kRows * kRowHeight - 2);
    update(ui);
}

void TripPage::update(UiContext& ui) {
    const auto& s = ui.gnss.state();
    const auto& c = ui.colors;
    const auto& trip = ui.gnss.trip();
    const auto& st = trip.stats();
    const uint64_t now = ui.gnss.now_ms();

    if (confirm_until_ms_ != 0 && now > confirm_until_ms_) {
        confirm_until_ms_ = 0;
    }

    const lv_color_t value_color = st.started ? c.text : c.text_dim;
    for (size_t i = 0; i < kRows; ++i) {
        set_text_color(left_[i].value, value_color);
        set_text_color(right_[i].value, value_color);
    }

    set_text(left_[0].value, format_distance(st.distance_m));
    set_text(left_[1].value, s.has_fix() ? speed_text(s.speed_kmh) : std::string(model::kUnknown));
    set_text(left_[2].value, speed_text(trip.average_moving_kmh()));
    set_text(left_[3].value, st.started ? speed_text(st.max_speed_kmh) : std::string(model::kUnknown));
    set_text(left_[4].value, model::format_duration_ms(st.moving_ms));
    set_text(left_[5].value, st.started ? model::format_duration_ms(now - st.start_ms) : std::string(model::kUnknown));
    set_text(left_[6].value, std::to_string(st.epochs) + "/" + std::to_string(st.rejected));

    recording_ = ui.gnss.track_recording();
    if (recording_) {
        set_text(left_[7].value, "REC " + std::to_string(ui.gnss.track_points()));
        set_text_color(left_[7].value, c.bad);
    }
    else {
        set_text(left_[7].value, "off");
        set_text_color(left_[7].value, c.text_dim);
    }

    set_text(right_[0].value, metres_text(st.started ? st.ascent_m : model::kNaN));
    set_text(right_[1].value, metres_text(st.started ? st.descent_m : model::kNaN));
    set_text(right_[2].value, metres_text(st.alt_min));
    set_text(right_[3].value, metres_text(st.alt_max));

    // Way back: from the current fix to the start point.
    if (st.started && s.has_fix()) {
        const auto back = model::geodesic(s.latitude, s.longitude, st.start_lat, st.start_lon);
        set_text(right_[4].value, format_distance(back.distance_m));
        if (back.distance_m >= 1.0) {
            char text[24];
            std::snprintf(text, sizeof(text), "%.0f° %s", back.initial_bearing_deg,
                          model::cardinal_16(back.initial_bearing_deg));
            set_text(right_[5].value, text);
        }
        else {
            set_text(right_[5].value, "here");
        }
    }
    else {
        set_text(right_[4].value, model::kUnknown);
        set_text(right_[5].value, model::kUnknown);
    }
    set_text(right_[6].value, st.started ? format_distance(st.max_from_start_m) : std::string(model::kUnknown));
    // Average over the whole trip time, stops included.
    const double elapsed_s = st.started ? static_cast<double>(now - st.start_ms) / 1000.0 : 0.0;
    set_text(right_[7].value, elapsed_s >= 1.0 ? speed_text(st.distance_m / elapsed_s * 3.6) : std::string(model::kUnknown));
}

bool TripPage::on_key(uint32_t key, UiContext& ui) {
    if (key == '7') {
        if (ui.gnss.track_recording()) {
            ui.gnss.stop_track();
        }
        else {
            ui.gnss.start_track();
        }
        update(ui);
        return true;
    }
    if (key != '6') {
        return false;
    }
    const uint64_t now = ui.gnss.now_ms();
    if (confirm_until_ms_ != 0 && now <= confirm_until_ms_) {
        ui.gnss.reset_trip();
        confirm_until_ms_ = 0;
    }
    else {
        confirm_until_ms_ = now + kConfirmMs;
    }
    update(ui);
    return true;
}

}  // namespace gnssui
