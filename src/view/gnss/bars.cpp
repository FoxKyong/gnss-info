/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "gnss/bars.h"

#include "device_status.h"
#include "gnss_viewmodel.h"

#include <algorithm>
#include <cstdio>
#include <ctime>
#include <string>

namespace gnssui {
namespace {

constexpr uint32_t kBatteryRefreshUpdates = 10;  // updates arrive ~1/s

lv_obj_t* make_flex_label(lv_obj_t* parent, const lv_font_t* font, lv_color_t color) {
    auto* label = make_label(parent, font, color, "");
    return label;
}

}  // namespace

// ---------------------------------------------------------------- StatusBar

StatusBar::StatusBar(lv_obj_t* parent, const UiContext& ui) {
    const auto& c = ui.colors;
    bar_ = make_box(parent, 0, 0, kWidth, kStatusBarHeight);
    lv_obj_set_style_bg_color(bar_, c.panel, 0);
    lv_obj_set_style_bg_opa(bar_, LV_OPA_COVER, 0);
    lv_obj_set_style_border_side(bar_, LV_BORDER_SIDE_BOTTOM, 0);
    lv_obj_set_style_border_width(bar_, 1, 0);
    lv_obj_set_style_border_color(bar_, c.grid, 0);

    page_label_ = make_label(bar_, ui.fonts.body_bold, c.accent, "");
    lv_obj_align(page_label_, LV_ALIGN_LEFT_MID, 4, 0);

    auto* right = make_box(bar_, 0, 0, 220, kStatusBarHeight);
    lv_obj_align(right, LV_ALIGN_RIGHT_MID, -4, 0);
    lv_obj_set_flex_flow(right, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(right, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(right, 6, 0);

    // Recording dot: a "REC" label would not fit next to the longest page titles.
    rec_ = lv_obj_create(right);
    lv_obj_remove_style_all(rec_);
    lv_obj_set_size(rec_, 8, 8);
    lv_obj_set_style_radius(rec_, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(rec_, c.bad, 0);
    lv_obj_set_style_bg_opa(rec_, LV_OPA_COVER, 0);
    lv_obj_add_flag(rec_, LV_OBJ_FLAG_HIDDEN);

    badge_ = lv_obj_create(right);
    lv_obj_remove_style_all(badge_);
    lv_obj_set_size(badge_, LV_SIZE_CONTENT, 14);
    lv_obj_set_style_radius(badge_, 3, 0);
    lv_obj_set_style_bg_opa(badge_, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_hor(badge_, 4, 0);
    lv_obj_clear_flag(badge_, LV_OBJ_FLAG_SCROLLABLE);
    badge_label_ = make_label(badge_, ui.fonts.small, c.badge_text, "");
    lv_obj_center(badge_label_);

    sats_label_ = make_flex_label(right, ui.fonts.body, c.text);
    battery_label_ = make_flex_label(right, ui.fonts.body, c.text);
    clock_label_ = make_flex_label(right, ui.fonts.body_bold, c.text);
}

void StatusBar::set_page(const char* title, int index, int count) {
    char text[48];
    std::snprintf(text, sizeof(text), "%s  %d/%d", title, index + 1, count);
    set_text(page_label_, text);
}

void StatusBar::update(const UiContext& ui) {
    const auto& c = ui.colors;
    const auto& gnss = ui.gnss;
    const auto& s = gnss.state();

    if (gnss.track_recording() == lv_obj_has_flag(rec_, LV_OBJ_FLAG_HIDDEN)) {
        if (gnss.track_recording()) {
            lv_obj_remove_flag(rec_, LV_OBJ_FLAG_HIDDEN);
        }
        else {
            lv_obj_add_flag(rec_, LV_OBJ_FLAG_HIDDEN);
        }
    }

    // Fix badge.
    const char* badge = s.fix_label();
    lv_color_t badge_color = c.bad;
    switch (gnss.data_state()) {
        case viewmodel::DataState::PortError:
            badge = "NO PORT";
            badge_color = c.bad;
            break;
        case viewmodel::DataState::NoData:
            badge = "NO DATA";
            badge_color = c.text_dim;
            break;
        case viewmodel::DataState::Unreadable:
            badge = "NO NMEA";
            badge_color = c.bad;
            break;
        case viewmodel::DataState::Receiving:
            if (s.has_fix()) {
                badge_color = s.fix_mode == 2 ? c.warn : c.good;
            }
            else if (s.position_valid) {
                badge_color = c.warn;  // estimated / manual
            }
            break;
    }
    set_text(badge_label_, badge);
    lv_obj_set_style_bg_color(badge_, badge_color, 0);

    // Satellites used / in view.
    char sats[24];
    if (ui.gnss.satellite_sentences_missing()) {
        // Used count from GGA only; no GSV means "in view" is unknown, not zero.
        std::snprintf(sats, sizeof(sats), "SAT %d/?", s.satellites_used());
    }
    else {
        std::snprintf(sats, sizeof(sats), "SAT %d/%d", s.satellites_used(), s.satellites_in_view());
    }
    set_text(sats_label_, sats);

    // Battery (device only; hidden when unknown).
    if (battery_tick_++ % kBatteryRefreshUpdates == 0) {
        const auto status = platform::read_device_status();
        if (status.battery_present && status.battery_percent >= 0) {
            char battery[16];
            std::snprintf(battery, sizeof(battery), "%s%d%%", status.battery_charging ? "+" : "",
                          std::clamp(status.battery_percent, 0, 100));
            set_text(battery_label_, battery);
            set_text_color(battery_label_, status.battery_percent <= 15 ? c.bad : c.text);
            lv_obj_remove_flag(battery_label_, LV_OBJ_FLAG_HIDDEN);
        }
        else {
            lv_obj_add_flag(battery_label_, LV_OBJ_FLAG_HIDDEN);
        }
    }

    // Local system clock.
    const std::time_t now = std::time(nullptr);
    std::tm local{};
    localtime_r(&now, &local);
    char clock[12];
    std::strftime(clock, sizeof(clock), "%H:%M:%S", &local);
    set_text(clock_label_, clock);
}

// ---------------------------------------------------------------- KeyBar

KeyBar::KeyBar(lv_obj_t* parent, const UiContext& ui) {
    const auto& c = ui.colors;
    auto* bar = make_box(parent, 0, kHeight - kKeyBarHeight, kWidth, kKeyBarHeight);
    lv_obj_set_style_bg_color(bar, c.panel, 0);
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
    lv_obj_set_style_border_side(bar, LV_BORDER_SIDE_TOP, 0);
    lv_obj_set_style_border_width(bar, 1, 0);
    lv_obj_set_style_border_color(bar, c.grid, 0);

    constexpr int kSlotWidth = 54;
    for (size_t i = 0; i < slots_.size(); ++i) {
        auto* slot = make_box(bar, kKeyCentres[i] - kSlotWidth / 2, 0, kSlotWidth, kKeyBarHeight);
        lv_obj_set_flex_flow(slot, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(slot, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(slot, 3, 0);

        auto* key = lv_obj_create(slot);
        lv_obj_remove_style_all(key);
        lv_obj_set_size(key, 11, 12);
        lv_obj_set_style_radius(key, 2, 0);
        lv_obj_set_style_border_width(key, 1, 0);
        lv_obj_set_style_border_color(key, c.text_dim, 0);
        lv_obj_clear_flag(key, LV_OBJ_FLAG_SCROLLABLE);
        char digit[2] = {static_cast<char>('4' + i), '\0'};
        auto* key_text = make_label(key, ui.fonts.small, c.label, digit);
        lv_obj_center(key_text);

        labels_[i] = make_label(slot, ui.fonts.small, c.text, "");
        slots_[i] = slot;
    }
}

void KeyBar::set_labels(const std::array<const char*, 5>& labels) {
    for (size_t i = 0; i < slots_.size(); ++i) {
        // Called on every refresh: only touch objects whose state changes.
        const bool hidden = lv_obj_has_flag(slots_[i], LV_OBJ_FLAG_HIDDEN);
        if (labels[i]) {
            set_text(labels_[i], labels[i]);
            if (hidden) {
                lv_obj_remove_flag(slots_[i], LV_OBJ_FLAG_HIDDEN);
            }
        }
        else if (!hidden) {
            lv_obj_add_flag(slots_[i], LV_OBJ_FLAG_HIDDEN);
        }
    }
}

}  // namespace gnssui
