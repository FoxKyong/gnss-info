/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Text for the map: rendered once from an LVGL font, then stamped into the
 * picture with a halo and at any angle, which LVGL labels cannot do.
 */

#pragma once

#include "lvgl.h"
#include "map_raster.h"

#include <string>
#include <unordered_map>

namespace gnssui {

class MapText {
public:
    // Valid until the next call. The size includes a border of one pixel.
    const model::MapStamp& get(const lv_font_t* font, const std::string& text);

private:
    std::unordered_map<std::string, model::MapStamp> cache_;
};

}  // namespace gnssui
