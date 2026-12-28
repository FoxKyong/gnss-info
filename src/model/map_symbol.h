/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Small pictograms for places on the map.
 */

#pragma once

#include <cstdint>
#include <string_view>

namespace model {

class MapRaster;

enum class MapSymbol : uint8_t {
    None, Peak, Hut, Station, Hospital, Castle, View, Church, Camp, Shop, School, Civic, Lodging, Sport, Culture,
    Fuel, Medical, Food, Bus, WaterSource, Parking, Guidepost, Other
};

struct MapSymbolStyle {
    uint32_t light, dark;     // colour, also of the name
    double zoom;              // shown from this zoom
    int weight;               // higher: placed first
    const char* picture[7];   // 7 x 7, '#' is white on the coloured tile; nullptr: a mere dot
};

// Protomaps "kind" of a point of interest; Other when it has no symbol of its own.
MapSymbol map_symbol(std::string_view kind);
const MapSymbolStyle& map_symbol_style(MapSymbol symbol);

// Half the size of a drawn symbol in pixels.
int map_symbol_radius(MapSymbol symbol);
void draw_map_symbol(MapRaster& out, MapSymbol symbol, float x, float y, bool dark);

}  // namespace model
