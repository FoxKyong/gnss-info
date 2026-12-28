/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * History graphs from the 1 Hz samples: satellites (view/tracked/used),
 * mean C/N0, or HDOP, over 2, 5 or 15 minutes, with a fix-state strip.
 */

#pragma once

#include "gnss/page.h"

#include <cstdint>

namespace gnssui {

class HistoryPage final : public Page {
public:
    ~HistoryPage() override;

    const char* title() const override { return "HISTORY"; }
    const char* help() const override {
        return "Last 15 minutes, one sample per second. Strip: fix (green 3D, yellow 2D, red none).\n6  satellites, C/N0 or HDOP\n7  window: 2, 5 or 15 min";
    }
    void build(lv_obj_t* parent, UiContext& ui) override;
    void update(UiContext& ui) override;
    const char* key6_label() const override;
    const char* key7_label() const override;
    bool on_key(uint32_t key, UiContext& ui) override;

private:
    enum class Metric { Satellites, Cn0, Hdop, Count };

    static void delete_cb(lv_event_t* event);
    void draw(UiContext& ui);

    lv_obj_t* canvas_{nullptr};
    lv_draw_buf_t* buffer_{nullptr};
    Metric metric_{Metric::Satellites};
    int span_index_{1};
    uint64_t drawn_samples_{UINT64_MAX};
};

}  // namespace gnssui
