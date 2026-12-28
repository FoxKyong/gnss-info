/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Dashboard: six large tiles readable at a glance while walking or driving
 * (speed, course, altitude, satellites, HDOP, fix with age).
 */

#pragma once

#include "gnss/page.h"

#include <array>

namespace gnssui {

class DashboardPage final : public Page {
public:
    const char* title() const override { return "DASHBOARD"; }
    const char* help() const override {
        return "Large numbers to read on the move. Course is averaged over up to 5 s and shown from 2.5 km/h (hidden below 1.5), max is the trip maximum.\n6  speed unit: km/h, m/s, kn, mph";
    }
    void build(lv_obj_t* parent, UiContext& ui) override;
    void update(UiContext& ui) override;
    const char* key6_label() const override;
    bool on_key(uint32_t key, UiContext& ui) override;

private:
    struct Tile {
        lv_obj_t* box{nullptr};
        lv_obj_t* title{nullptr};
        lv_obj_t* value{nullptr};
        lv_obj_t* detail{nullptr};
    };

    static constexpr size_t kTiles = 6;
    std::array<Tile, kTiles> tiles_{};
    int speed_unit_{0};  // mirror of ui.settings for key6_label()
};

}  // namespace gnssui
