/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Compass from the CardputerZero's magnetometer: a rose that turns with the
 * device, the heading of its top edge, true or magnetic, and the calibration.
 * Exists only on devices with the sensor.
 */

#pragma once

#include "gnss/page.h"

#include <array>

namespace gnssui {

class CompassPage final : public Page {
public:
    ~CompassPage() override;

    const char* title() const override { return "COMPASS"; }
    const char* help() const override {
        return "Heading of the top edge; true north needs one fix. Green dot: GNSS course. Orange: do not rely on it.\n"
               "6  true or magnetic north\n"
               "7  calibrate, away from iron, with the Cap on";
    }
    bool needs_data() const override { return false; }
    void build(lv_obj_t* parent, UiContext& ui) override;
    void update(UiContext& ui) override;
    const char* key6_label() const override { return calibrating_ ? nullptr : "North"; }
    const char* key7_label() const override { return calibrating_ ? "Cancel" : "Calib"; }
    bool on_key(uint32_t key, UiContext& ui) override;

private:
    static constexpr size_t kRows = 5;
    static constexpr uint32_t kRefreshMs = 100;

    static void delete_cb(lv_event_t* event);
    static void timer_cb(lv_timer_t* timer);
    void draw(UiContext& ui, double heading, double course, bool trusted);
    void show_calibration(UiContext& ui);

    UiContext* ui_{nullptr};
    lv_timer_t* timer_{nullptr};
    lv_obj_t* canvas_{nullptr};
    lv_draw_buf_t* buffer_{nullptr};
    lv_obj_t* heading_{nullptr};
    lv_obj_t* cardinal_{nullptr};
    lv_obj_t* readout_{nullptr};      // heading, rows and message
    lv_obj_t* calibration_{nullptr};  // shown instead while calibrating
    lv_obj_t* progress_text_{nullptr};
    lv_obj_t* progress_bar_{nullptr};
    lv_obj_t* message_{nullptr};
    std::array<InfoRow, kRows> rows_{};
    int drawn_heading_{-2};  // whole degrees, -1 none
    int drawn_course_{-2};
    int drawn_trusted_{-1};
    bool calibrating_{false};
    uint64_t needs_fix_until_ms_{0};  // key 6 pressed while true north is unknown
};

}  // namespace gnssui
