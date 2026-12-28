/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Fix quality: fix type, quality and mode, time to first fix, fix age,
 * DOP with a rating, altitude references and accuracy estimate (GST).
 */

#pragma once

#include "gnss/page.h"

#include <array>

namespace gnssui {

class FixPage final : public Page {
public:
    const char* title() const override { return "FIX"; }
    const char* help() const override {
        return "Fix type and quality, time to first fix, DOP with a rating, altitudes and geoid. The accuracy rows need GST sentences.";
    }
    void build(lv_obj_t* parent, UiContext& ui) override;
    void update(UiContext& ui) override;

private:
    struct Row {
        lv_obj_t* label{nullptr};
        lv_obj_t* value{nullptr};
    };

    static constexpr size_t kRows = 8;
    std::array<Row, kRows> left_{};
    std::array<Row, kRows> right_{};
    std::array<lv_obj_t*, 3> dop_bars_{};
};

}  // namespace gnssui
