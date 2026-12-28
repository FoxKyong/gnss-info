/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "map_layers.h"

#include <sstream>

namespace model {
namespace {

constexpr struct {
    const char* name;
    const char* title;
} kLayers[kMapLayerCount] = {
    {"contours", "Contour lines"},   {"trails", "Marked trails"},
    {"names", "Street names"},       {"buildings", "Buildings"},
    {"sights", "Nature, sights"},    {"transport", "Transport, parking"},
    {"shops", "Shops, food, beds"},  {"services", "Schools, services"},
};

}  // namespace

bool MapLayers::shows(MapSymbol symbol) const {
    switch (symbol) {
        case MapSymbol::None:
        case MapSymbol::Peak:
        case MapSymbol::Hut: return true;
        case MapSymbol::Castle:
        case MapSymbol::View:
        case MapSymbol::Church:
        case MapSymbol::Camp:
        case MapSymbol::Culture:
        case MapSymbol::Guidepost:
        case MapSymbol::WaterSource: return shows(MapLayer::Sights);
        case MapSymbol::Station:
        case MapSymbol::Bus:
        case MapSymbol::Fuel:
        case MapSymbol::Parking: return shows(MapLayer::Transport);
        case MapSymbol::Shop:
        case MapSymbol::Food:
        case MapSymbol::Lodging: return shows(MapLayer::Shops);
        case MapSymbol::Hospital:
        case MapSymbol::Medical:
        case MapSymbol::School:
        case MapSymbol::Civic:
        case MapSymbol::Sport:
        case MapSymbol::Other: return shows(MapLayer::Services);
    }
    return true;
}

std::string MapLayers::hidden_text() const {
    std::string text;
    for (int i = 0; i < kMapLayerCount; ++i) {
        if (!shows(static_cast<MapLayer>(i))) {
            text += (text.empty() ? "" : ",") + std::string(kLayers[i].name);
        }
    }
    return text;
}

MapLayers MapLayers::from_hidden_text(const std::string& text) {
    MapLayers layers;
    std::istringstream in(text);
    std::string name;
    while (std::getline(in, name, ',')) {
        for (int i = 0; i < kMapLayerCount; ++i) {
            const auto layer = static_cast<MapLayer>(i);
            if (name == kLayers[i].name && layers.shows(layer)) {
                layers.toggle(layer);
            }
        }
    }
    return layers;
}

const char* MapLayers::title(MapLayer layer) {
    return kLayers[static_cast<int>(layer)].title;
}

}  // namespace model
