/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "map_tile.h"

#include "pmtiles.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <string_view>

namespace model {
namespace {

constexpr int kPoint = 1;
constexpr int kLine = 2;
constexpr int kPolygon = 3;

struct Value {
    std::string_view text;
    int64_t number{0};
};

struct Tags {
    std::string_view kind, kind_detail, color, name;
    int64_t main_contour{0}, index{0}, shared{1}, population_rank{0}, elevation{0}, contour_elevation{0};
    bool has_elevation{false};
    bool tunnel{false};
};

int64_t zigzag(uint64_t n) {
    return static_cast<int64_t>(n >> 1) ^ -static_cast<int64_t>(n & 1);
}

std::string_view text_of(const ProtoReader& r) {
    return {reinterpret_cast<const char*>(r.data()), r.size()};
}

int64_t whole(double value) {
    return std::isfinite(value) && std::fabs(value) < 1e9 ? static_cast<int64_t>(std::lround(value)) : 0;
}

Value read_value(ProtoReader r) {
    Value value;
    while (r.more()) {
        const uint64_t key = r.varint();
        const auto field = key >> 3;
        const int wire = static_cast<int>(key & 7);
        if (field == 1 && wire == 2) {
            value.text = text_of(r.sub());
        }
        else if (field == 2 && wire == 5) {
            const auto bits = static_cast<uint32_t>(r.fixed(4));
            float number = 0.0f;
            std::memcpy(&number, &bits, sizeof(number));
            value.number = whole(number);
        }
        else if (field == 3 && wire == 1) {
            const uint64_t bits = r.fixed(8);
            double number = 0.0;
            std::memcpy(&number, &bits, sizeof(number));
            value.number = whole(number);
        }
        else if (wire == 0) {
            const uint64_t number = r.varint();
            value.number = field == 6 ? zigzag(number) : static_cast<int64_t>(number);
        }
        else {
            r.skip(wire);
        }
    }
    return value;
}

template <size_t N>
bool one_of(std::string_view kind, const std::string_view (&kinds)[N]) {
    return std::find(std::begin(kinds), std::end(kinds), kind) != std::end(kinds);
}

MapShape classify(std::string_view layer, const Tags& tags, int geometry) {
    const auto kind = tags.kind;
    if (geometry == kPolygon) {
        if (layer == "landcover" || layer == "landuse") {
            static constexpr std::string_view kGrass[] = {
                "grassland", "park", "meadow", "grass", "garden", "village_green", "scrub", "allotments", "pitch",
                "playground", "recreation_ground", "golf_course", "cemetery", "wetland", "dog_park", "orchard"};
            static constexpr std::string_view kSpecial[] = {
                "industrial", "commercial", "railway", "military", "school", "kindergarten", "university", "college",
                "hospital", "aerodrome", "runway", "quarry"};
            if (kind == "forest" || kind == "wood") return MapShape::Forest;
            if (one_of(kind, kGrass)) return MapShape::Grass;
            if (kind == "farmland") return MapShape::Farmland;
            if (kind == "barren" || kind == "sand" || kind == "beach" || kind == "bare_rock") return MapShape::Barren;
            if (kind == "residential" || kind == "urban_area") return MapShape::Urban;
            if (one_of(kind, kSpecial)) return MapShape::Special;
        }
        else if (layer == "water") {
            return MapShape::Water;
        }
        else if (layer == "buildings") {
            return MapShape::Building;
        }
        return MapShape::None;
    }
    if (geometry != kLine) {
        return MapShape::None;
    }
    if (layer == "water") return MapShape::Stream;
    if (layer == "contours") return tags.main_contour ? MapShape::MainContour : MapShape::Contour;
    if (layer == "hiking") return MapShape::Hiking;
    if (layer == "roads") {
        if (kind == "highway") return MapShape::Highway;
        if (kind == "major_road") return MapShape::MajorRoad;
        if (kind == "minor_road") {
            const auto detail = tags.kind_detail;
            return detail == "service" || detail == "driveway" || detail == "parking_aisle" ? MapShape::ServiceRoad
                                                                                             : MapShape::MinorRoad;
        }
        if (kind == "other" && (tags.kind_detail == "living_street" || tags.kind_detail == "busway")) {
            return MapShape::MinorRoad;
        }
        if (kind == "path") return MapShape::Path;
        if (kind == "rail" && !tags.tunnel) return MapShape::Rail;  // an underground line helps nobody outside
    }
    return MapShape::None;
}

uint8_t mark_index(std::string_view color) {
    return color == "red" ? 0 : color == "blue" ? 1 : color == "green" ? 2 : color == "yellow" ? 3 : 4;
}

// False: not shown on the map.
bool make_label(std::string_view layer, const Tags& tags, MapTile::Label& label) {
    label.text = std::string(tags.name);
    label.rank = static_cast<int32_t>(std::clamp<int64_t>(tags.population_rank, 0, 100));
    if (layer == "places") {
        const auto detail = tags.kind_detail;
        if (tags.kind != "locality" && tags.kind != "neighbourhood" && tags.kind != "macrohood") return false;
        if (detail == "city") label.kind = MapLabelKind::City;
        else if (detail == "town") label.kind = MapLabelKind::Town;
        else if (detail == "village") label.kind = MapLabelKind::Village;
        else if (detail == "locality") label.kind = MapLabelKind::Locality;
        else label.kind = MapLabelKind::Hamlet;  // also suburbs and lonely houses
        return !label.text.empty();
    }
    // Famous summits are often tagged as attractions; their elevation tells.
    if (tags.kind == "peak" || tags.kind == "volcano" || (tags.kind == "attraction" && tags.has_elevation)) {
        label.kind = MapLabelKind::Peak;
        label.symbol = MapSymbol::Peak;
        if (tags.has_elevation) {
            label.rank = static_cast<int32_t>(std::clamp<int64_t>(tags.elevation, -1000, 9000));
            label.text += (label.text.empty() ? "" : " ") + std::to_string(label.rank);
        }
        return !label.text.empty();
    }
    static constexpr std::string_view kAreas[] = {"park", "garden", "cemetery", "grave_yard", "forest", "wood", "meadow",
                                                  "nature_reserve", "water", "wetland", "zoo", "recreation_ground",
                                                  "golf_course", "winter_sports", "scree", "bare_rock"};
    if (one_of(tags.kind, kAreas)) {
        label.kind = MapLabelKind::Area;
        return !label.text.empty();
    }
    // Units of administration and areas that are no landmarks.
    static constexpr std::string_view kHidden[] = {
        "administrative", "cadastral", "religious_administration", "protected_area", "national_park", "construction",
        "residential", "tertiary", "secondary", "living_street", "pedestrian", "flowerbed", "brownfield", "greenfield",
        "scrub", "grassland", "grass", "farmland", "bleachers", "apartment", "recycling", "bench", "waste_basket",
        "toilets", "parcel_locker", "vending_machine", "bicycle_parking", "parking_space", "parking_entrance", "political", "statistical", "census", "postal_code", "track", "neighbourhood"};
    if (one_of(tags.kind, kHidden)) {
        return false;
    }
    label.symbol = map_symbol(tags.kind);
    label.kind = label.symbol == MapSymbol::Hut ? MapLabelKind::Hut : MapLabelKind::Poi;
    label.rank = map_symbol_style(label.symbol).weight;
    // A symbol says something without a name, a mere dot does not.
    return !label.text.empty() || (label.symbol != MapSymbol::Other && label.symbol != MapSymbol::Guidepost);
}

int16_t to_int16(int64_t v) {
    return static_cast<int16_t>(std::clamp<int64_t>(v, INT16_MIN, INT16_MAX));
}

void decode_geometry(ProtoReader geometry, int64_t extent, const MapTile::Part& style, MapTile& out) {
    int64_t x = 0;
    int64_t y = 0;
    MapTile::Part part;
    const auto begin = [&] {
        part = style;
        part.start = static_cast<uint32_t>(out.points.size() / 2);
        part.count = 0;
        part.x0 = part.y0 = INT16_MAX;
        part.x1 = part.y1 = INT16_MIN;
    };
    const auto end = [&] {
        if (part.count >= 2) {
            out.parts.push_back(part);
        }
    };
    begin();
    while (geometry.more()) {
        const uint64_t command = geometry.varint();
        const auto op = command & 7;
        if (op == 7) {  // close the ring: filling does it
            continue;
        }
        if (op != 1 && op != 2) {
            throw MapError("bad geometry in map data");
        }
        for (uint64_t n = command >> 3; n > 0; --n) {
            // Clamped, so that damaged steps cannot overflow.
            x = std::clamp<int64_t>(x + std::clamp<int64_t>(zigzag(geometry.varint()), INT32_MIN, INT32_MAX), INT32_MIN, INT32_MAX);
            y = std::clamp<int64_t>(y + std::clamp<int64_t>(zigzag(geometry.varint()), INT32_MIN, INT32_MAX), INT32_MIN, INT32_MAX);
            if (op == 1) {
                end();
                begin();
            }
            const int16_t px = to_int16(x * MapTile::kExtent / extent);
            const int16_t py = to_int16(y * MapTile::kExtent / extent);
            out.points.push_back(px);
            out.points.push_back(py);
            ++part.count;
            part.x0 = std::min(part.x0, px);
            part.x1 = std::max(part.x1, px);
            part.y0 = std::min(part.y0, py);
            part.y1 = std::max(part.y1, py);
        }
    }
    end();
}

void decode_label(ProtoReader geometry, int64_t extent, MapTile::Label label, MapTile& out) {
    if ((geometry.varint() & 7) != 1) {
        throw MapError("bad geometry in map data");
    }
    const int64_t x = std::clamp<int64_t>(zigzag(geometry.varint()), INT32_MIN, INT32_MAX) * MapTile::kExtent / extent;
    const int64_t y = std::clamp<int64_t>(zigzag(geometry.varint()), INT32_MIN, INT32_MAX) * MapTile::kExtent / extent;
    // Points just outside belong to the next tile and would come twice.
    if (x < 0 || y < 0 || x >= MapTile::kExtent || y >= MapTile::kExtent) {
        return;
    }
    label.x = static_cast<int16_t>(x);
    label.y = static_cast<int16_t>(y);
    out.labels.push_back(std::move(label));
}

void decode_layer(ProtoReader layer, MapTile& out) {
    std::string_view name;
    std::vector<std::string_view> keys;
    std::vector<Value> values;
    std::vector<ProtoReader> features;
    std::map<std::string_view, uint16_t> names;  // already in out.names
    int64_t extent = MapTile::kExtent;
    while (layer.more()) {
        const uint64_t key = layer.varint();
        const auto field = key >> 3;
        const int wire = static_cast<int>(key & 7);
        if (field == 1 && wire == 2) name = text_of(layer.sub());
        else if (field == 2 && wire == 2) features.push_back(layer.sub());
        else if (field == 3 && wire == 2) keys.push_back(text_of(layer.sub()));
        else if (field == 4 && wire == 2) values.push_back(read_value(layer.sub()));
        else if (field == 5 && wire == 0) extent = static_cast<int64_t>(std::clamp<uint64_t>(layer.varint(), 1, 1u << 20));
        else layer.skip(wire);
    }
    const bool labels = name == "places" || name == "pois";
    static constexpr std::string_view kDrawn[] = {"landcover", "landuse", "water", "buildings",
                                                  "contours", "hiking", "roads"};
    if (!labels && !one_of(name, kDrawn)) {
        return;
    }
    for (ProtoReader feature : features) {
        ProtoReader tag_list;
        ProtoReader geometry;
        int type = 0;
        while (feature.more()) {
            const uint64_t key = feature.varint();
            const auto field = key >> 3;
            const int wire = static_cast<int>(key & 7);
            if (field == 2 && wire == 2) tag_list = feature.sub();
            else if (field == 3 && wire == 0) type = static_cast<int>(feature.varint() & 3);
            else if (field == 4 && wire == 2) geometry = feature.sub();
            else feature.skip(wire);
        }
        Tags tags;
        while (tag_list.more()) {
            const uint64_t k = tag_list.varint();
            const uint64_t v = tag_list.varint();
            if (k >= keys.size() || v >= values.size()) {
                throw MapError("bad tag in map data");
            }
            const auto key = keys[k];
            const auto& value = values[v];
            if (key == "kind") tags.kind = value.text;
            else if (key == "kind_detail") tags.kind_detail = value.text;
            else if (key == "name") tags.name = value.text;
            else if (key == "color") tags.color = value.text;
            else if (key == "idx") tags.main_contour = value.number;
            else if (key == "i") tags.index = value.number;
            else if (key == "n") tags.shared = value.number;
            else if (key == "population_rank") tags.population_rank = value.number;
            else if (key == "is_tunnel") tags.tunnel = value.number != 0;
            else if (key == "ele") tags.contour_elevation = value.number;
            else if (key == "elevation") {
                tags.elevation = value.number;
                tags.has_elevation = true;
            }
        }
        if (labels) {
            MapTile::Label label;
            if (type == kPoint && make_label(name, tags, label)) {
                decode_label(geometry, extent, std::move(label), out);
            }
            continue;
        }
        MapTile::Part style;
        style.shape = classify(name, tags, type);
        if (style.shape == MapShape::None) {
            continue;
        }
        style.mark = mark_index(tags.color);
        style.shared = static_cast<uint8_t>(std::clamp<int64_t>(tags.shared, 1, 4));
        style.index = static_cast<uint8_t>(std::clamp<int64_t>(tags.index, 0, style.shared - 1));
        if (style.shape == MapShape::MainContour) {
            const std::string text = std::to_string(tags.contour_elevation);
            const auto known = std::find(out.names.begin(), out.names.end(), text);
            style.name = static_cast<uint16_t>(known - out.names.begin());
            if (known == out.names.end()) {
                out.names.push_back(text);
            }
        }
        else if (!tags.name.empty() && (name == "roads" || name == "water") && out.names.size() < UINT16_MAX) {
            const auto added = names.emplace(tags.name, static_cast<uint16_t>(out.names.size()));
            if (added.second) {
                out.names.emplace_back(tags.name);
            }
            style.name = added.first->second;
        }
        decode_geometry(geometry, extent, style, out);
    }
}

}  // namespace

std::shared_ptr<const MapTile> MapTile::decode(const std::vector<uint8_t>& bytes) {
    auto tile = std::make_shared<MapTile>();
    ProtoReader r(bytes.data(), bytes.data() + bytes.size());
    while (r.more()) {
        const uint64_t key = r.varint();
        if (key == (3 << 3 | 2)) {
            decode_layer(r.sub(), *tile);
        }
        else {
            r.skip(static_cast<int>(key & 7));
        }
    }
    tile->points.shrink_to_fit();
    tile->parts.shrink_to_fit();
    return tile;
}

}  // namespace model
