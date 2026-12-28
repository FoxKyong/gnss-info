/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Signal: SNR bar chart per satellite (C/N0, dB-Hz), coloured by constellation.
 * Key 6 cycles the filter (all, used, one system), key 7 the sort order.
 */

#pragma once

#include "gnss/page.h"

namespace gnssui {

class SignalPage final : public Page {
public:
    ~SignalPage() override;

    const char* title() const override { return "SIGNAL"; }
    const char* help() const override {
        return "Signal strength (C/N0) of each satellite; dashed line: mean of the used ones. Above 30 dB-Hz is good.\n6  filter: all, used, one system\n7  sort: system, C/N0, elevation";
    }
    bool needs_satellite_data() const override { return true; }
    void build(lv_obj_t* parent, UiContext& ui) override;
    void update(UiContext& ui) override;
    const char* key6_label() const override;
    const char* key7_label() const override;
    bool on_key(uint32_t key, UiContext& ui) override;

private:
    enum class Filter { All, Used, Gps, Glonass, Galileo, BeiDou, Qzss, NavIC, Sbas, Count };
    enum class Sort { System, Snr, Elevation, Count };

    static void delete_cb(lv_event_t* event);

    lv_obj_t* canvas_{nullptr};
    lv_draw_buf_t* buffer_{nullptr};
    Filter filter_{Filter::All};
    Sort sort_{Sort::System};
};

}  // namespace gnssui
