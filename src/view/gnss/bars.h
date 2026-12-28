/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Top status bar (page, fix badge, satellites, battery, clock) and the bottom
 * key bar that labels the physical keys 4..8.
 */

#pragma once

#include "gnss/ui_kit.h"

#include <array>

namespace gnssui {

class StatusBar {
public:
    StatusBar(lv_obj_t* parent, const UiContext& ui);

    void set_page(const char* title, int index, int count);
    void update(const UiContext& ui);

private:
    lv_obj_t* bar_{nullptr};
    lv_obj_t* page_label_{nullptr};
    lv_obj_t* rec_{nullptr};  // red dot while a GPX track is recorded
    lv_obj_t* badge_{nullptr};
    lv_obj_t* badge_label_{nullptr};
    lv_obj_t* sats_label_{nullptr};
    lv_obj_t* battery_label_{nullptr};
    lv_obj_t* clock_label_{nullptr};
    uint32_t battery_tick_{0};
};

class KeyBar {
public:
    KeyBar(lv_obj_t* parent, const UiContext& ui);

    // Labels for keys 4..8; nullptr hides a slot.
    void set_labels(const std::array<const char*, 5>& labels);

private:
    std::array<lv_obj_t*, 5> slots_{};
    std::array<lv_obj_t*, 5> labels_{};
};

}  // namespace gnssui
