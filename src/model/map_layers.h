/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Parts of the map that can be switched off.
 */

#pragma once

#include "map_symbol.h"

#include <cstdint>
#include <string>

namespace model {

enum class MapLayer : uint8_t { Contours, Trails, Names, Buildings, Sights, Transport, Shops, Services };
constexpr int kMapLayerCount = 8;

class MapLayers {
public:
    bool shows(MapLayer layer) const { return (hidden_ & bit(layer)) == 0; }
    void toggle(MapLayer layer) { hidden_ ^= bit(layer); }
    bool operator==(const MapLayers& other) const { return hidden_ == other.hidden_; }

    bool shows(MapSymbol symbol) const;  // summits and mountain huts always

    // Names of the hidden layers for the config file: "contours,shops". Unknown ones are ignored.
    std::string hidden_text() const;
    static MapLayers from_hidden_text(const std::string& text);

    static const char* title(MapLayer layer);  // for the menu

private:
    static uint32_t bit(MapLayer layer) { return 1u << static_cast<int>(layer); }
    uint32_t hidden_{0};
};

}  // namespace model
