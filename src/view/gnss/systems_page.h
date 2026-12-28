/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Systems: per-constellation table (in view, tracked, used, mean/max C/N0,
 * signals by name) with a totals row.
 */

#pragma once

#include "gnss/page.h"

#include <array>

namespace gnssui {

class SystemsPage final : public Page {
public:
    const char* title() const override { return "SYSTEMS"; }
    const char* help() const override {
        return "Visible, tracked and used satellites per system, mean and best C/N0, and the signals received.\n6  mean over all or over used satellites";
    }
    bool needs_satellite_data() const override { return true; }
    void build(lv_obj_t* parent, UiContext& ui) override;
    void update(UiContext& ui) override;
    const char* key6_label() const override { return used_only_ ? "SNR used" : "SNR all"; }
    bool on_key(uint32_t key, UiContext& ui) override;

private:
    struct Row {
        lv_obj_t* dot{nullptr};
        lv_obj_t* name{nullptr};
        lv_obj_t* view{nullptr};
        lv_obj_t* tracked{nullptr};
        lv_obj_t* used{nullptr};
        lv_obj_t* mean{nullptr};
        lv_obj_t* max{nullptr};
        lv_obj_t* signals{nullptr};
    };

    Row make_row(lv_obj_t* parent, const UiContext& ui, const lv_font_t* font);
    void place_row(Row& row, int y, bool visible);

    static constexpr size_t kMaxRows = 7;
    std::array<Row, kMaxRows> rows_{};
    Row total_{};
    lv_obj_t* separator_{nullptr};
    bool used_only_{false};
};

}  // namespace gnssui
