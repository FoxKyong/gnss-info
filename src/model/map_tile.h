/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * One vector tile (MVT) reduced to what the Map page draws. Layers and kinds
 * are those of the Protomaps basemap, plus "contours" and "hiking".
 */

#pragma once

#include "map_symbol.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace model {

enum class MapShape : uint8_t {
    None,
    Forest, Grass, Farmland, Barren, Urban, Special, Water, Building,  // areas; Special: industry, schools, hospitals
    Stream, Contour, MainContour, Highway, MajorRoad, MinorRoad, ServiceRoad, Path, Rail, Hiking,  // lines
};

// Most important first. Area: parks, cemeteries and the like, a name without a symbol.
enum class MapLabelKind : uint8_t { City, Town, Village, Peak, Hamlet, Hut, Poi, Area, Locality };

struct MapTile {
    static constexpr int kExtent = 4096;

    // One line or ring.
    struct Part {
        uint32_t start{0}, count{0};  // points
        MapShape shape{MapShape::None};
        uint8_t mark{0};             // hiking: colour, index into MapPalette::marks
        uint8_t index{0}, shared{1};  // hiking: the index-th of `shared` marks on the same way
        uint16_t name{0};             // index into names, 0 = none
        int16_t x0{0}, y0{0}, x1{0}, y1{0};  // bounds
    };
    struct Label {
        int16_t x{0}, y{0};
        MapLabelKind kind{MapLabelKind::Poi};
        int32_t rank{0};  // higher first within a kind: population rank, elevation or weight of the symbol
        MapSymbol symbol{MapSymbol::None};
        std::string text;  // may be empty for a Poi
    };

    std::vector<int16_t> points;  // x, y, x, y, ...; 0..kExtent, a little more around the tile
    std::vector<Part> parts;
    std::vector<Label> labels;
    std::vector<std::string> names{std::string()};  // of streets and rivers, elevations of main contours

    // Throws MapError on damaged data. No bytes give an empty tile.
    static std::shared_ptr<const MapTile> decode(const std::vector<uint8_t>& bytes);
};

}  // namespace model
