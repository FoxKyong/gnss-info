/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Polar sky plot drawn on an RGB565 canvas.
 *  filled dot   = used in fix
 *  tinted dot   = tracked (SNR > 0), not used
 *  outline only = in view, no signal
 */

#pragma once

#include "gnss/ui_kit.h"

namespace gnssui {

class SkyPlot {
public:
    struct Options {
        bool show_prn{false};
        bool show_course{true};
        int dot_radius{3};
    };

    SkyPlot(lv_obj_t* parent, int x, int y, int size, Options options);
    ~SkyPlot();

    SkyPlot(const SkyPlot&) = delete;
    SkyPlot& operator=(const SkyPlot&) = delete;

    void update(const UiContext& ui, const model::GnssState& state);
    void set_options(const Options& options) { options_ = options; }
    const Options& options() const { return options_; }

private:
    static void delete_cb(lv_event_t* event);

    lv_obj_t* canvas_{nullptr};
    lv_draw_buf_t* buffer_{nullptr};
    int size_{0};
    Options options_;
};

}  // namespace gnssui
