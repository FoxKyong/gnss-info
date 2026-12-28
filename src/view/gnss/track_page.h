/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Sketch of the way since the start or the last trip reset: north up, scale
 * bar, start and current position. No map behind it. Key 6 changes the zoom,
 * key 7 starts and stops a GPX track.
 */

#pragma once

#include "gnss/page.h"

#include "track_sketch.h"

#include <array>
#include <cstdint>

namespace gnssui {

class TrackPage final : public Page {
public:
    ~TrackPage() override;

    const char* title() const override { return "TRACK"; }
    const char* help() const override {
        return "Your way since the start or the last Trip reset. Ring: start, dot: you. Not a map, north is up.\n"
               "6  zoom: whole way, or 100 m to 5 km around you\n"
               "7  record a GPX track; that part is drawn in red";
    }
    void build(lv_obj_t* parent, UiContext& ui) override;
    void update(UiContext& ui) override;
    const char* key6_label() const override { return "Zoom"; }
    const char* key7_label() const override { return recording_ ? "Stop" : "Rec"; }
    bool on_key(uint32_t key, UiContext& ui) override;

private:
    static constexpr size_t kRows = 6;

    static void delete_cb(lv_event_t* event);
    void draw(UiContext& ui);

    lv_obj_t* canvas_{nullptr};
    lv_draw_buf_t* buffer_{nullptr};
    std::array<InfoRow, kRows> rows_{};
    model::SketchView view_;
    uint32_t drawn_version_{0};
    int drawn_zoom_{-1};
    bool recording_{false};
};

}  // namespace gnssui
