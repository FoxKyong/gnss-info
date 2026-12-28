/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * NMEA monitor: live sentence stream coloured by talker (all, or without the
 * satellite sentences), or a per-sentence table with counts, rates and age.
 */

#pragma once

#include "gnss/page.h"

#include <array>

namespace gnssui {

class NmeaPage final : public Page {
public:
    ~NmeaPage() override;

    const char* title() const override { return "NMEA"; }
    const char* help() const override {
        return "Raw sentences as they arrive, coloured by system, with counters and errors.\n6  pause\n7  all, wrapped, without satellite sentences, statistics";
    }
    void build(lv_obj_t* parent, UiContext& ui) override;
    void update(UiContext& ui) override;
    const char* key6_label() const override;
    const char* key7_label() const override;
    bool on_key(uint32_t key, UiContext& ui) override;

private:
    // All: one row per sentence, clipped. Wrap: long sentences continue on
    // the next row. Position: without GSV/GSA, wrapped. Stats: table.
    enum class View { All, Wrap, Position, Stats, Count };

    void update_live(UiContext& ui);
    void update_stats(UiContext& ui);

    static constexpr size_t kLines = 9;
    static constexpr size_t kStatRows = 8;
    lv_obj_t* header_{nullptr};
    std::array<lv_obj_t*, kLines> lines_{};
    std::array<lv_obj_t*, kStatRows * 2> stats_{};
    View view_{View::All};
    viewmodel::GnssViewModel* gnss_{nullptr};  // to un-pause when the page goes away
};

}  // namespace gnssui
