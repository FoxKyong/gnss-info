/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Overview: position/motion/time table, DOP and per-system counts, sky plot.
 */

#pragma once

#include "gnss/page.h"
#include "gnss/sky_plot.h"
#include "gnss_format.h"

#include <array>
#include <memory>

namespace gnssui {

class OverviewPage final : public Page {
public:
    const char* title() const override { return "OVERVIEW"; }
    const char* help() const override {
        return "Position, motion, time, DOP and satellites per system, with a small sky plot.\n6  coordinate format: DEG, DMS, DDM\n7  PRN numbers on the sky plot";
    }
    void build(lv_obj_t* parent, UiContext& ui) override;
    void update(UiContext& ui) override;
    const char* key6_label() const override;
    const char* key7_label() const override { return "PRN"; }
    bool on_key(uint32_t key, UiContext& ui) override;

private:
    struct Row {
        lv_obj_t* label{nullptr};
        lv_obj_t* value{nullptr};
    };

    Row make_row(lv_obj_t* parent, const UiContext& ui, int x, int y, int width, const char* label);

    static constexpr size_t kRows = 8;
    std::array<Row, kRows> left_{};
    std::array<Row, kRows> right_{};
    std::unique_ptr<SkyPlot> sky_;
    model::CoordinateFormat coordinate_format_{model::CoordinateFormat::Decimal};  // mirror for key6_label()
};

}  // namespace gnssui
