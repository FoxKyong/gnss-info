/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Coordinates: the current position in every format at once (decimal, DMS,
 * DDM, UTM, MGRS, Maidenhead, Plus Code, Geohash).
 */

#pragma once

#include "gnss/page.h"

#include <array>

namespace gnssui {

class CoordsPage final : public Page {
public:
    const char* title() const override { return "COORDS"; }
    const char* help() const override {
        return "The position in eight formats: decimal degrees, DMS, DDM, UTM, MGRS, Maidenhead locator, Plus Code and geohash.";
    }
    void build(lv_obj_t* parent, UiContext& ui) override;
    void update(UiContext& ui) override;

private:
    static constexpr size_t kRows = 8;
    std::array<InfoRow, kRows> rows_{};
};

}  // namespace gnssui
