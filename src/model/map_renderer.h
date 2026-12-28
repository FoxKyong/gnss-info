/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Draws a vector map (PmTiles) into a 32-bit picture: north up, Web Mercator.
 * Text is left to the caller, see labels().
 */

#pragma once

#include "map_layers.h"
#include "map_raster.h"
#include "map_tile.h"
#include "pmtiles.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <list>
#include <memory>
#include <string>
#include <vector>

namespace model {

struct MapPoint {
    double x{0.0}, y{0.0};  // pixels from the upper left corner of the picture
};

struct GeoPoint {
    double latitude{0.0}, longitude{0.0};
};

// Place and scale of a picture.
class MapProjection {
public:
    MapProjection() = default;
    MapProjection(GeoPoint centre, double zoom, int width, int height);

    MapPoint to_pixels(GeoPoint place) const;
    GeoPoint to_place(MapPoint pixels) const;
    double metres_per_px() const { return metres_per_px_; }  // in the middle
    double left() const { return left_; }  // of the whole world in pixels at this zoom
    double top() const { return top_; }

private:
    double world_{256.0};  // size of the world in pixels
    double left_{0.0}, top_{0.0};
    double metres_per_px_{1.0};
};

struct MapPalette {
    uint32_t background, farmland, barren, urban, special, grass, forest, water;
    uint32_t contour, main_contour, stream, building;
    uint32_t casing, rail, rail_gap, path, minor_road, major_road, highway;
    uint32_t mark_casing;
    std::array<uint32_t, 5> marks;  // red, blue, green, yellow, other
};
const MapPalette& map_palette(bool dark);

// Where a text of this width fits along a line: nearly straight pieces inside
// the picture, those near the middle of the line first. The angle keeps it readable.
struct MapTextPlace {
    MapPoint middle;
    double angle{0.0};  // radians clockwise, -pi/2 to pi/2
};
std::vector<MapTextPlace> places_along(const std::vector<MapPoint>& line, double width, int picture_width, int picture_height);

class MapRenderer {
public:
    static constexpr double kMaxZoom = 19.0;  // tiles are enlarged past the map's own zoom

    struct Label {
        float x{0.0f}, y{0.0f};  // pixels
        MapLabelKind kind{MapLabelKind::Poi};
        int32_t rank{0};
        MapSymbol symbol{MapSymbol::None};
        std::string text;
    };

    // Name of a street or river, or elevation of a main contour, along its line.
    struct LineLabel {
        MapShape shape{MapShape::None};
        std::string text;
        std::vector<MapPoint> line;  // pixels
        double length{0.0};
    };

    explicit MapRenderer(const std::string& path) : map_(path) {}  // throws MapError

    PmTiles& map() { return map_; }

    // Damaged or unreadable tiles stay empty; see error().
    void draw(MapRaster& out, const MapProjection& projection, double zoom, const MapPalette& palette,
              const MapLayers& layers = {});

    // Names inside the picture drawn last that suit its zoom, most important first.
    const std::vector<Label>& labels() const { return labels_; }

    // The same for lines: larger roads first, then the longer ones.
    const std::vector<LineLabel>& line_labels() const { return line_labels_; }

    // Last problem with a tile, empty when there was none.
    const std::string& error() const { return error_; }

private:
    struct Placed {
        std::shared_ptr<const MapTile> tile;
        float x, y;  // upper left corner in the picture
    };

    std::shared_ptr<const MapTile> tile(int zoom, uint32_t x, uint32_t y);
    void collect_labels(const MapRaster& out, double zoom, const MapLayers& layers);
    void collect_line_labels(const MapRaster& out, double zoom, const MapLayers& layers);

    static constexpr size_t kCachedTiles = 12;

    PmTiles map_;
    std::list<std::pair<uint64_t, std::shared_ptr<const MapTile>>> cache_;  // used last first
    std::vector<Placed> placed_;
    std::vector<Label> labels_;
    std::vector<LineLabel> line_labels_;
    std::string error_;
};

}  // namespace model
