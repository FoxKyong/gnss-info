/*
 * SPDX-License-Identifier: MIT
 *
 * Trip computer since start (or the last reset): distance, speeds, moving
 * and elapsed time, ascent/descent, altitude range, way back to the start.
 * Key 6 resets after a confirmation press; key 7 starts and stops a GPX track.
 */

#pragma once

#include "gnss/page.h"

#include <array>
#include <cstdint>

namespace gnssui {

class TripPage final : public Page {
public:
    const char* title() const override { return "TRIP"; }
    const char* help() const override {
        return "Counts while moving faster than 2 km/h with HDOP up to 10, from start or the last reset. Kept while the app runs.\n"
               "6  reset (press twice within 3 s)\n"
               "7  record a GPX track: a point every second while moving, every 30 s standing. "
               "Files in ~/.local/share/gnss-info/tracks";
    }
    void build(lv_obj_t* parent, UiContext& ui) override;
    void update(UiContext& ui) override;
    const char* key6_label() const override { return confirm_until_ms_ ? "Sure?" : "Reset"; }
    const char* key7_label() const override { return recording_ ? "Stop" : "Rec"; }
    bool on_key(uint32_t key, UiContext& ui) override;

private:
    static constexpr size_t kRows = 8;
    static constexpr uint64_t kConfirmMs = 3000;
    std::array<InfoRow, kRows> left_{};
    std::array<InfoRow, kRows> right_{};
    uint64_t confirm_until_ms_{0};
    bool recording_{false};
};

}  // namespace gnssui
