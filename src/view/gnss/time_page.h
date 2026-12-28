/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Time: GNSS UTC and local time (device time zone), date, day of year,
 * ISO and GPS week, time of week, Unix time, leap seconds, and how far the
 * system clock is from GNSS time.
 */

#pragma once

#include "gnss/page.h"

#include <array>

namespace gnssui {

class TimePage final : public Page {
public:
    const char* title() const override { return "TIME"; }
    const char* help() const override {
        return "Time from the satellites, local time, GPS week and time of week, and how far the system clock is off (Sys - GNSS).";
    }
    void build(lv_obj_t* parent, UiContext& ui) override;
    void update(UiContext& ui) override;

private:
    lv_obj_t* utc_title_{nullptr};
    lv_obj_t* utc_clock_{nullptr};
    lv_obj_t* utc_date_{nullptr};
    lv_obj_t* local_title_{nullptr};
    lv_obj_t* local_clock_{nullptr};
    lv_obj_t* local_date_{nullptr};
    static constexpr size_t kRows = 4;
    std::array<InfoRow, kRows> left_{};
    std::array<InfoRow, kRows> right_{};
};

}  // namespace gnssui
