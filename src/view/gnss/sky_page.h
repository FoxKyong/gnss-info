/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Sky: large sky plot with PRN labels and a per-constellation summary.
 */

#pragma once

#include "gnss/page.h"
#include "gnss/sky_plot.h"

#include <array>
#include <memory>

namespace gnssui {

class SkyPage final : public Page {
public:
    const char* title() const override { return "SKY"; }
    const char* help() const override {
        return "Satellites by direction and elevation; the centre is straight up. Filled: used in the fix. Ring: tracked. Faint ring: in view, no signal.\n6  PRN numbers";
    }
    bool needs_satellite_data() const override { return true; }
    void build(lv_obj_t* parent, UiContext& ui) override;
    void update(UiContext& ui) override;
    const char* key6_label() const override { return "PRN"; }
    bool on_key(uint32_t key, UiContext& ui) override;

private:
    struct SystemRow {
        model::GnssSystem system;
        lv_obj_t* row{nullptr};
        lv_obj_t* counts{nullptr};
        lv_obj_t* snr{nullptr};
    };

    std::unique_ptr<SkyPlot> sky_;
    std::array<SystemRow, 7> rows_{};
    lv_obj_t* footer_{nullptr};
};

}  // namespace gnssui
