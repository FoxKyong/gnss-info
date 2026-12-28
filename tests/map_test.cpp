// SPDX-License-Identifier: GPL-3.0-or-later
// Vector maps: PMTiles files, tile decoding, drawing, choice of the map, damaged data.

#include "map_library.h"
#include "map_renderer.h"

#include <zlib.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <random>
#include <string>
#include <vector>

using namespace model;
namespace fs = std::filesystem;

namespace {

int checks = 0;
int failures = 0;

#define CHECK(cond)                                                       \
    do {                                                                  \
        ++checks;                                                         \
        if (!(cond)) {                                                    \
            ++failures;                                                   \
            std::fprintf(stderr, "%s:%d: CHECK(%s)\n", __FILE__, __LINE__, #cond); \
        }                                                                 \
    } while (0)

using Bytes = std::vector<uint8_t>;

// ---- writing test data

void put_varint(Bytes& out, uint64_t v) {
    for (; v >= 128; v >>= 7) out.push_back(static_cast<uint8_t>(v | 128));
    out.push_back(static_cast<uint8_t>(v));
}

void put_bytes(Bytes& out, int field, const Bytes& value) {
    put_varint(out, static_cast<uint64_t>(field) << 3 | 2);
    put_varint(out, value.size());
    out.insert(out.end(), value.begin(), value.end());
}

void put_text(Bytes& out, int field, const std::string& value) {
    put_bytes(out, field, Bytes(value.begin(), value.end()));
}

void put_number(Bytes& out, int field, uint64_t value) {
    put_varint(out, static_cast<uint64_t>(field) << 3);
    put_varint(out, value);
}

uint64_t zigzag(int64_t v) {
    return static_cast<uint64_t>(v) << 1 ^ static_cast<uint64_t>(v >> 63);
}

struct Feature {
    int type;  // 1 point, 2 line, 3 polygon
    std::map<std::string, std::string> texts;
    std::map<std::string, int64_t> numbers;
    std::vector<std::pair<int, int>> points;
};

Bytes layer(const std::string& name, const std::vector<Feature>& features, int extent = 4096) {
    Bytes out, keys, values;
    uint64_t count = 0;
    put_text(out, 1, name);
    for (const auto& f : features) {
        Bytes tags, geometry, feature;
        const auto tag = [&](const std::string& key, const Bytes& value) {
            put_text(keys, 3, key);
            put_bytes(values, 4, value);
            put_varint(tags, count);
            put_varint(tags, count++);
        };
        for (const auto& [key, text] : f.texts) {
            Bytes value;
            put_text(value, 1, text);
            tag(key, value);
        }
        for (const auto& [key, number] : f.numbers) {
            Bytes value;
            put_number(value, 6, zigzag(number));
            tag(key, value);
        }
        int x = 0, y = 0;
        for (size_t i = 0; i < f.points.size(); ++i) {
            if (i == 0) put_varint(geometry, 1 << 3 | 1);
            if (i == 1) put_varint(geometry, (f.points.size() - 1) << 3 | 2);
            put_varint(geometry, zigzag(f.points[i].first - x));
            put_varint(geometry, zigzag(f.points[i].second - y));
            x = f.points[i].first;
            y = f.points[i].second;
        }
        if (f.type == 3) put_varint(geometry, 1 << 3 | 7);
        put_bytes(feature, 2, tags);
        put_number(feature, 3, static_cast<uint64_t>(f.type));
        put_bytes(feature, 4, geometry);
        put_bytes(out, 2, feature);
    }
    out.insert(out.end(), keys.begin(), keys.end());
    out.insert(out.end(), values.begin(), values.end());
    put_number(out, 5, static_cast<uint64_t>(extent));
    Bytes tile;
    put_bytes(tile, 3, out);
    return tile;
}

Bytes gzip(const Bytes& in) {
    z_stream z{};
    deflateInit2(&z, 6, Z_DEFLATED, 15 + 16, 8, Z_DEFAULT_STRATEGY);
    Bytes out(deflateBound(&z, in.size()) + 64);
    z.next_in = const_cast<Bytef*>(in.data());
    z.avail_in = static_cast<uInt>(in.size());
    z.next_out = out.data();
    z.avail_out = static_cast<uInt>(out.size());
    deflate(&z, Z_FINISH);
    out.resize(z.total_out);
    deflateEnd(&z);
    return out;
}

struct Entry {
    uint64_t id, run, length, offset;
};

Bytes directory(const std::vector<Entry>& entries) {
    Bytes out;
    put_varint(out, entries.size());
    uint64_t last = 0;
    for (const auto& e : entries) {
        put_varint(out, e.id - last);
        last = e.id;
    }
    for (const auto& e : entries) put_varint(out, e.run);
    for (const auto& e : entries) put_varint(out, e.length);
    for (const auto& e : entries) put_varint(out, e.offset + 1);
    return gzip(out);
}

struct MapSpec {
    std::map<uint64_t, Bytes> tiles;  // by tile id
    int min_zoom{0}, max_zoom{14};
    double west{15.0}, south{50.0}, east{16.0}, north{51.0};
    std::string metadata{R"({"name":"test"})"};
    bool leaves{false};
};

Bytes pmtiles(const MapSpec& spec) {
    Bytes data;
    std::vector<Entry> entries;
    for (const auto& [id, tile] : spec.tiles) {
        const Bytes packed = gzip(tile);
        entries.push_back({id, 1, packed.size(), data.size()});
        data.insert(data.end(), packed.begin(), packed.end());
    }
    Bytes leaf_section;
    Bytes root = directory(entries);
    if (spec.leaves) {  // one leaf per tile
        std::vector<Entry> top;
        for (const auto& e : entries) {
            const Bytes leaf = directory({e});
            top.push_back({e.id, 0, leaf.size(), leaf_section.size()});
            leaf_section.insert(leaf_section.end(), leaf.begin(), leaf.end());
        }
        root = directory(top);
    }
    Bytes metadata = gzip(Bytes(spec.metadata.begin(), spec.metadata.end()));
    Bytes out(127);
    const auto u64 = [&](size_t at, uint64_t v) { for (int i = 0; i < 8; ++i) out[at + i] = static_cast<uint8_t>(v >> (8 * i)); };
    const auto degrees = [&](size_t at, double v) {
        const auto n = static_cast<uint32_t>(static_cast<int32_t>(std::lround(v * 1e7)));
        for (int i = 0; i < 4; ++i) out[at + i] = static_cast<uint8_t>(n >> (8 * i));
    };
    const std::string magic = "PMTiles\3";
    std::copy(magic.begin(), magic.end(), out.begin());
    const uint64_t metadata_at = 127 + root.size();
    const uint64_t leaves_at = metadata_at + metadata.size();
    u64(8, 127);
    u64(16, root.size());
    u64(24, metadata_at);
    u64(32, metadata.size());
    u64(40, leaves_at);
    u64(48, leaf_section.size());
    u64(56, leaves_at + leaf_section.size());
    u64(64, data.size());
    out[97] = 2;
    out[98] = 2;
    out[99] = 1;
    out[100] = static_cast<uint8_t>(spec.min_zoom);
    out[101] = static_cast<uint8_t>(spec.max_zoom);
    degrees(102, spec.west);
    degrees(106, spec.south);
    degrees(110, spec.east);
    degrees(114, spec.north);
    for (const Bytes* part : {&root, &metadata, &leaf_section, &data}) out.insert(out.end(), part->begin(), part->end());
    return out;
}

class TempDir {
public:
    TempDir() {
        std::string pattern = (fs::temp_directory_path() / "gnss-info-map-XXXXXX").string();
        path_ = mkdtemp(pattern.data());
    }
    ~TempDir() { fs::remove_all(path_); }
    std::string write(const std::string& name, const Bytes& bytes) const {
        const auto file = path_ / name;
        std::ofstream(file, std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        return file.string();
    }
    std::string path() const { return path_.string(); }

private:
    fs::path path_;
};

template <typename F>
std::string error_of(F f) {
    try {
        f();
    }
    catch (const MapError& e) {
        return e.what();
    }
    return {};
}

// ---- tests

// Tile of zoom 14 with its middle, for drawing tests.
struct At14 {
    uint32_t x{8908}, y{5542};
    uint64_t id() const { return PmTiles::tile_id(14, x, y); }
    GeoPoint middle() const { return MapProjection({0, 0}, 14.0, 0, 0).to_place({(x + 0.5) * 256.0 - 2097152.0, (y + 0.5) * 256.0 - 2097152.0}); }
};

void test_tile_ids() {
    CHECK(PmTiles::tile_id(0, 0, 0) == 0);
    CHECK(PmTiles::tile_id(1, 0, 0) == 1);
    CHECK(PmTiles::tile_id(1, 0, 1) == 2);
    CHECK(PmTiles::tile_id(1, 1, 1) == 3);
    CHECK(PmTiles::tile_id(1, 1, 0) == 4);
    CHECK(PmTiles::tile_id(2, 0, 0) == 5);
    // A curve: every tile of a zoom once, neighbours one step apart.
    const int zoom = 5;
    std::map<uint64_t, std::pair<int, int>> seen;
    for (int y = 0; y < 32; ++y) {
        for (int x = 0; x < 32; ++x) seen[PmTiles::tile_id(zoom, x, y)] = {x, y};
    }
    CHECK(seen.size() == 1024);
    CHECK(seen.begin()->first == 341 && seen.rbegin()->first == 341 + 1023);
    bool steps = true;
    for (auto a = seen.begin(), b = std::next(a); b != seen.end(); ++a, ++b) {
        steps = steps && std::abs(a->second.first - b->second.first) + std::abs(a->second.second - b->second.second) == 1;
    }
    CHECK(steps);
}

void test_file() {
    TempDir dir;
    const Bytes tile_a = layer("water", {{3, {}, {}, {{0, 0}, {4096, 0}, {4096, 4096}, {0, 4096}}}});
    const Bytes tile_b = layer("roads", {{2, {{"kind", "highway"}}, {}, {{0, 0}, {4096, 4096}}}});
    MapSpec spec;
    spec.tiles[PmTiles::tile_id(3, 4, 2)] = tile_a;
    spec.tiles[PmTiles::tile_id(3, 5, 2)] = tile_b;
    spec.metadata = R"({"name":"t","attribution":"<a href=\"https:\/\/x.org\">&copy; OpenStreetMap contributors<\/a>, \u00a9 Mapterhorn &amp; co"})";
    for (const bool leaves : {false, true}) {
        spec.leaves = leaves;
        PmTiles map(dir.write("a.pmtiles", pmtiles(spec)));
        CHECK(map.tile(3, 4, 2) == tile_a);
        CHECK(map.tile(3, 5, 2) == tile_b);
        CHECK(map.tile(3, 4, 2) == tile_a);
        CHECK(map.tile(3, 0, 0).empty());
        CHECK(map.tile(0, 0, 0).empty());
        CHECK(map.tile(14, 16383, 16383).empty());
        CHECK(map.attribution() == "© OpenStreetMap contributors, © Mapterhorn & co");
        CHECK(std::fabs(map.header().west - 15.0) < 1e-6 && std::fabs(map.header().north - 51.0) < 1e-6);
    }
    CHECK(plain_json_text(R"({"a":1})", "attribution").empty());
    CHECK(plain_json_text(R"({"attribution": 5})", "attribution").empty());
    CHECK(plain_json_text(R"({"attribution":"open)", "attribution") == "open");
    CHECK(plain_json_text("{\"attribution\":\"x\\", "attribution") == "x");
}

void test_refused_files() {
    TempDir dir;
    const auto open_error = [&](const Bytes& bytes) {
        const auto path = dir.write("x.pmtiles", bytes);
        return error_of([&] { PmTiles map(path); });
    };
    CHECK(!error_of([&] { PmTiles map(dir.path() + "/none.pmtiles"); }).empty());
    CHECK(!error_of([&] { PmTiles map(dir.path()); }).empty());
    CHECK(!open_error({}).empty());
    Bytes good = pmtiles({});
    CHECK(open_error(good).empty());
    const auto changed = [&](size_t at, uint8_t value) {
        Bytes bytes = good;
        bytes[at] = value;
        return open_error(bytes);
    };
    CHECK(changed(0, 'X') == "not a PMTiles file");
    CHECK(changed(7, 2) == "PMTiles version 2 is not supported");
    CHECK(changed(99, 2) == "not a vector map");  // PNG tiles
    CHECK(changed(98, 4) == "compression of the map is not supported");
    CHECK(!changed(101, 60).empty());
    CHECK(!changed(15, 0xff).empty());  // root directory far outside
    CHECK(!changed(18, 0xff).empty());  // huge root directory
}

void test_decode() {
    CHECK(MapTile::decode({})->parts.empty());
    const auto trail = MapTile::decode(layer("hiking", {{2, {{"color", "green"}}, {{"i", 1}, {"n", 2}}, {{0, 0}, {256, 512}, {300, 5000}}}}, 1024));
    CHECK(trail->parts.size() == 1);
    CHECK(trail->points.size() == 6);
    if (trail->parts.size() == 1 && trail->points.size() == 6) {
        const auto& p = trail->parts[0];
        CHECK(p.shape == MapShape::Hiking && p.mark == 2 && p.index == 1 && p.shared == 2 && p.count == 3);
        CHECK(trail->points[2] == 1024 && trail->points[3] == 2048);  // scaled to 4096
        CHECK(p.y1 == 20000);
    }
    const auto contours = MapTile::decode(layer("contours", {{2, {}, {{"idx", 1}}, {{0, 0}, {9, 9}}}, {2, {}, {{"idx", 0}}, {{0, 0}, {9, 9}}}}));
    CHECK(contours->parts.size() == 2 && contours->parts[0].shape == MapShape::MainContour &&
          contours->parts[1].shape == MapShape::Contour);
    const auto rails = MapTile::decode(layer("roads", {{2, {{"kind", "rail"}}, {{"is_tunnel", 1}}, {{0, 0}, {9, 9}}}, {2, {{"kind", "rail"}}, {}, {{0, 0}, {9, 9}}}}));
    CHECK(rails->parts.size() == 1 && rails->parts[0].shape == MapShape::Rail);
    CHECK(MapTile::decode(layer("boundaries", {{2, {{"kind", "country"}}, {}, {{0, 0}, {9, 9}}}}))->parts.empty());

    const auto pois = MapTile::decode(layer("pois", {
        {1, {{"kind", "attraction"}, {"name", "Sněžka"}}, {{"elevation", 1603}}, {{100, 200}}},
        {1, {{"kind", "attraction"}, {"name", "Rock"}}, {}, {{100, 200}}},
        {1, {{"kind", "peak"}, {"name", "Nameless height"}}, {}, {{100, 200}}},
        {1, {{"kind", "alpine_hut"}, {"name", "Hut"}}, {}, {{100, 200}}},
        {1, {{"kind", "administrative"}, {"name", "District"}}, {}, {{100, 200}}},
        {1, {{"kind", "bus_stop"}}, {}, {{100, 200}}},                                   // a symbol will do
        {1, {{"kind", "information"}}, {}, {{100, 200}}},                                // nameless board
        {1, {{"kind", "hairdresser"}}, {}, {{100, 200}}},
        {1, {{"kind", "park"}, {"name", "Park"}}, {}, {{100, 200}}},
        {1, {{"kind", "peak"}}, {{"elevation", 1000}}, {{100, 200}}},                    // no name: the elevation
        {1, {{"kind", "peak"}, {"name", "Next tile"}}, {}, {{-5, 200}}}}));
    CHECK(pois->labels.size() == 7);
    if (pois->labels.size() == 7) {
        CHECK(pois->labels[6].text == "1000" && pois->labels[6].kind == MapLabelKind::Peak);  // a spot height
        CHECK(pois->labels[4].symbol == MapSymbol::Bus && pois->labels[4].kind == MapLabelKind::Poi);
        CHECK(pois->labels[5].symbol == MapSymbol::None && pois->labels[5].kind == MapLabelKind::Area);
        CHECK(pois->labels[0].text == "Sněžka 1603" && pois->labels[0].kind == MapLabelKind::Peak && pois->labels[0].rank == 1603);
        CHECK(pois->labels[0].x == 100 && pois->labels[0].y == 200);
        CHECK(pois->labels[1].kind == MapLabelKind::Poi && pois->labels[1].symbol == MapSymbol::Culture);
        CHECK(pois->labels[2].kind == MapLabelKind::Peak && pois->labels[2].text == "Nameless height");
        CHECK(pois->labels[3].kind == MapLabelKind::Hut);
    }
}

void test_names() {
    TempDir dir;
    const At14 at;
    MapSpec spec;
    // One street in two pieces that meet, a side street of the same name, a contour.
    Bytes tile = layer("roads", {
        {2, {{"kind", "minor_road"}, {"kind_detail", "residential"}, {"name", "Long"}}, {}, {{0, 2048}, {2048, 2048}}},
        {2, {{"kind", "minor_road"}, {"kind_detail", "residential"}, {"name", "Long"}}, {}, {{4096, 2060}, {2048, 2048}}},
        {2, {{"kind", "minor_road"}, {"kind_detail", "residential"}, {"name", "Long"}}, {}, {{2048, 2048}, {2048, 3000}}},
        {2, {{"kind", "minor_road"}, {"kind_detail", "service"}}, {}, {{0, 100}, {4096, 100}}}});
    const Bytes contour = layer("contours", {{2, {}, {{"idx", 1}, {"ele", 250}}, {{0, 1000}, {4096, 1000}}}});
    tile.insert(tile.end(), contour.begin(), contour.end());
    spec.tiles[at.id()] = tile;
    const auto decoded = MapTile::decode(tile);
    CHECK(decoded->names.size() == 3 && decoded->parts.size() == 5 && decoded->parts[3].shape == MapShape::ServiceRoad);
    MapRenderer map(dir.write("a.pmtiles", pmtiles(spec)));
    std::vector<uint32_t> px(400 * 400);
    MapRaster out(px.data(), 400, 400, 400);
    const MapProjection projection(at.middle(), 15.0, 400, 400);
    map.draw(out, projection, 15.0, map_palette(false));
    const auto& labels = map.line_labels();
    CHECK(labels.size() == 3);
    if (labels.size() == 3) {
        CHECK(labels[0].text == "Long" && labels[0].line.size() == 3 && std::fabs(labels[0].length - 512.0) < 1.0);
        CHECK(labels[1].text == "Long" && labels[1].line.size() == 2);
        CHECK(labels[2].text == "250" && labels[2].shape == MapShape::MainContour);
    }
    MapLayers layers;
    layers.toggle(MapLayer::Names);
    layers.toggle(MapLayer::Contours);
    map.draw(out, projection, 15.0, map_palette(false), layers);
    CHECK(map.line_labels().empty());
}

void test_places_along() {
    const std::vector<MapPoint> level{{10, 50}, {190, 50}};
    auto places = places_along(level, 60, 200, 100);
    CHECK(!places.empty() && std::fabs(places[0].middle.x - 100) < 0.01 && std::fabs(places[0].middle.y - 50) < 0.01 && places[0].angle == 0.0);
    CHECK(places_along(level, 400, 200, 100).empty());                       // too long a name
    CHECK(places_along({{10, 1}, {190, 1}}, 60, 200, 100).empty());          // at the very edge
    CHECK(places_along({{10, 50}}, 60, 200, 100).empty());
    CHECK(places_along({{50, 50}, {50, 50}}, 60, 200, 100).empty());
    // Backwards and upwards: never upside down.
    places = places_along({{190, 60}, {10, 50}}, 60, 200, 100);
    CHECK(!places.empty() && std::fabs(places[0].angle) < 0.1);
    places = places_along({{100, 190}, {100, 10}}, 60, 200, 200);
    CHECK(!places.empty() && std::fabs(places[0].angle - 1.5708) < 0.001);
    // A sharp corner: only on the straight arms.
    places = places_along({{10, 10}, {110, 10}, {110, 110}}, 60, 200, 200);
    CHECK(!places.empty());
    for (const auto& p : places) CHECK(std::fabs(p.middle.x - 110) < 4 || std::fabs(p.middle.y - 10) < 4);
}

void test_layers() {
    MapLayers layers;
    CHECK(layers.hidden_text().empty() && layers.shows(MapLayer::Shops) && layers.shows(MapSymbol::Food));
    layers = MapLayers::from_hidden_text("shops,nonsense,contours,shops");
    CHECK(!layers.shows(MapLayer::Shops) && !layers.shows(MapSymbol::Food) && layers.shows(MapSymbol::Bus));
    CHECK(layers.shows(MapSymbol::Peak));
    CHECK(layers.hidden_text() == "contours,shops");
}

void test_stamp() {
    // A bar of 9 x 1, level and upright.
    const MapStamp bar(9, 1, [](int, int) { return uint8_t{255}; });
    CHECK(bar.width == 11 && bar.height == 3);
    std::vector<uint32_t> px(21 * 21);
    MapRaster r(px.data(), 21, 21, 21);
    r.clear(0x808080);
    r.stamp(bar, 10.5f, 10.5f, 0.0f, 0, 0xffffff);
    CHECK(r.pixel(10, 10) == 0 && r.pixel(6, 10) == 0 && r.pixel(10, 9) == 0xffffff && r.pixel(5, 10) == 0xffffff);
    CHECK(r.pixel(4, 10) == 0x808080 && r.pixel(10, 12) == 0x808080);
    r.clear(0x808080);
    r.stamp(bar, 10.5f, 10.5f, 1.5708f, 0, 0xffffff);
    CHECK((r.pixel(10, 6) & 255) < 8 && (r.pixel(9, 10) & 255) > 247 && r.pixel(4, 10) == 0x808080);
    // Partly and fully outside, and empty.
    for (const float at : {-100.0f, 0.0f, 21.0f, 100.0f}) r.stamp(bar, at, at, 0.7f, 0, 0xffffff);
    r.stamp(MapStamp(), 10, 10, 0.0f, 0, 0);
    for (int i = 0; i <= static_cast<int>(MapSymbol::Other); ++i) {
        for (const float at : {-3.0f, 0.0f, 10.0f, 22.0f}) draw_map_symbol(r, static_cast<MapSymbol>(i), at, at, i % 2 == 0);
    }
}

void test_opacity() {
    std::vector<uint32_t> px(16);
    MapRaster r(px.data(), 4, 4, 4);
    r.clear(0);
    r.dot(2, 2, 20);
    r.paint(0xffffff, 0.5f);
    CHECK((r.pixel(1, 1) & 255) > 120 && (r.pixel(1, 1) & 255) < 135);
    r.dot(2, 2, 20);
    r.paint(0x123456);
    CHECK(r.pixel(1, 1) == 0x123456);
}

void test_raster() {
    // A rectangle with fractional sides covers its exact area.
    std::vector<uint32_t> px(40 * 20, 0x123456);
    MapRaster r(px.data(), 30, 20, 40);
    r.clear(0);
    r.edge(5.5f, 3.25f, 5.5f, 10.0f);
    r.edge(5.5f, 10.0f, 20.0f, 10.0f);
    r.edge(20.0f, 10.0f, 20.0f, 3.25f);
    r.edge(20.0f, 3.25f, 5.5f, 3.25f);
    r.paint(0xffffff);
    CHECK(r.pixel(4, 5) == 0 && r.pixel(6, 5) == 0xffffff && r.pixel(19, 9) == 0xffffff && r.pixel(20, 9) == 0);
    CHECK(std::abs(static_cast<int>(r.pixel(5, 5) & 255) - 127) <= 1);
    CHECK(std::abs(static_cast<int>(r.pixel(10, 3) & 255) - 191) <= 1);
    CHECK(px[35] == 0x123456);  // the rest of the row is left alone

    // Shapes far over all sides fill the picture and nothing else.
    r.clear(0);
    r.edge(-1e5f, -1e5f, -1e5f, 1e5f);
    r.edge(-1e5f, 1e5f, 1e5f, 1e5f);
    r.edge(1e5f, 1e5f, 1e5f, -1e5f);
    r.edge(1e5f, -1e5f, -1e5f, -1e5f);
    r.paint(0xff);
    bool full = true;
    for (int y = 0; y < 20; ++y) for (int x = 0; x < 30; ++x) full = full && r.pixel(x, y) == 0xff;
    CHECK(full);

    // Pieces of one line with round joins do not cancel out or show.
    r.clear(0);
    r.stroke(2, 10, 15, 10, 1.5f);
    r.dot(15, 10, 1.5f);
    r.stroke(15, 10, 28, 10, 1.5f);
    r.paint(0xff00);
    CHECK(r.pixel(8, 10) == 0xff00 && r.pixel(14, 10) == 0xff00 && r.pixel(15, 10) == 0xff00 && r.pixel(15, 9) == 0xff00);
    CHECK(r.pixel(15, 6) == 0 && r.pixel(15, 13) == 0);

    // Nothing left over from the shape before.
    r.clear(0);
    r.paint(0xffffff);
    CHECK(r.pixel(15, 10) == 0);
}

void test_projection() {
    const GeoPoint centre{50.736, 15.74};
    const MapProjection p(centre, 15.0, 320, 132);
    const auto middle = p.to_pixels(centre);
    CHECK(std::fabs(middle.x - 160.0) < 1e-6 && std::fabs(middle.y - 66.0) < 1e-6);
    const auto back = p.to_place({20.0, 100.0});
    CHECK(back.longitude < centre.longitude && back.latitude < centre.latitude);
    const auto again = p.to_pixels(back);
    CHECK(std::fabs(again.x - 20.0) < 1e-6 && std::fabs(again.y - 100.0) < 1e-6);
    CHECK(std::fabs(p.metres_per_px() - 3.0233) < 0.001);
    // 100 px to the north are 100 * metres_per_px metres.
    const double metres = (p.to_place({160.0, -34.0}).latitude - centre.latitude) * 111230.0;
    CHECK(std::fabs(metres - 302.3) < 1.0);
    // The poles are not in this projection.
    CHECK(std::isfinite(p.to_pixels({90.0, 0.0}).y));
}

void test_draw() {
    TempDir dir;
    const At14 at;
    MapSpec spec;
    Bytes tile = layer("landcover", {{3, {{"kind", "forest"}}, {}, {{0, 0}, {2048, 0}, {2048, 4096}, {0, 4096}}}});
    const Bytes road = layer("roads", {{2, {{"kind", "highway"}}, {}, {{0, 2048}, {4096, 2048}}}});
    const Bytes names = layer("places", {
        {1, {{"kind", "locality"}, {"kind_detail", "hamlet"}, {"name", "Small"}}, {{"population_rank", 2}}, {{2048, 2048}}},
        {1, {{"kind", "locality"}, {"kind_detail", "town"}, {"name", "Big"}}, {{"population_rank", 9}}, {{1024, 2048}}},
        {1, {{"kind", "locality"}, {"kind_detail", "locality"}, {"name", "Field"}}, {}, {{1024, 1024}}}});
    tile.insert(tile.end(), road.begin(), road.end());
    tile.insert(tile.end(), names.begin(), names.end());
    spec.tiles[at.id()] = tile;
    MapRenderer map(dir.write("a.pmtiles", pmtiles(spec)));

    std::vector<uint32_t> px(100 * 60);
    MapRaster out(px.data(), 100, 60, 100);
    const auto& c = map_palette(false);
    map.draw(out, MapProjection(at.middle(), 14.0, 100, 60), 14.0, c);
    CHECK(out.pixel(20, 5) == c.forest);
    CHECK(out.pixel(80, 5) == c.background);
    CHECK(out.pixel(20, 30) == c.highway && out.pixel(80, 30) == c.highway);
    CHECK(map.error().empty());
    CHECK(map.labels().size() == 1);  // the town is outside, the field too small for this zoom
    map.draw(out, MapProjection(at.middle(), 14.0, 100, 60), 14.0, map_palette(true));
    CHECK(out.pixel(20, 5) == map_palette(true).forest);

    // Enlarged past the last zoom of the map.
    std::vector<uint32_t> large_px(320 * 132);
    MapRaster large(large_px.data(), 320, 132, 320);
    map.draw(large, MapProjection(at.middle(), 16.0, 320, 132), 16.0, c);
    CHECK(large.pixel(10, 5) == c.forest && large.pixel(310, 5) == c.background && large.pixel(10, 66) == c.highway);

    map.draw(large, MapProjection(at.middle(), 14.0, 320, 132), 14.0, c);
    CHECK(map.labels().size() == 2);
    if (map.labels().size() == 2) {
        CHECK(map.labels()[0].text == "Big" && std::fabs(map.labels()[0].x - 96.0f) < 0.01f);
        CHECK(map.labels()[1].text == "Small");
    }

    // Outside the map: background only.
    map.draw(out, MapProjection({10.0, 10.0}, 14.0, 100, 60), 14.0, c);
    CHECK(out.pixel(50, 30) == c.background && map.labels().empty() && map.error().empty());
    map.draw(out, MapProjection({85.0, 179.99}, 3.0, 100, 60), 3.0, c);
    CHECK(out.pixel(50, 30) == c.background);
}

void test_library() {
    TempDir dir;
    MapSpec country, area;
    country.west = 12.0; country.east = 19.0; country.south = 48.0; country.north = 51.1;
    area.west = 15.3; area.east = 16.0; area.south = 50.6; area.north = 50.85;
    dir.write("country.pmtiles", pmtiles(country));
    dir.write("area.pmtiles", pmtiles(area));
    dir.write("broken.pmtiles", {1, 2, 3});
    dir.write("notes.txt", {1, 2, 3});
    fs::create_directory(dir.path() + "/folder.pmtiles");
    MapLibrary library;
    library.scan(dir.path());
    CHECK(library.files().size() == 2);
    CHECK(library.problems().size() == 1 && library.problems()[0] == "broken.pmtiles: cannot be read");
    const auto name = [&](double lat, double lon) {
        const auto* file = library.best_for(lat, lon);
        return file ? file->name : std::string("-");
    };
    CHECK(name(50.7, 15.7) == "area");
    CHECK(name(50.0, 14.4) == "country");
    CHECK(name(40.0, 14.4) == "-");
    library.scan(dir.path() + "/missing");
    CHECK(library.files().empty() && library.problems().empty());
}

// Damaged files must end in an error or an odd picture, never in a crash
// (run with the sanitizers).
void test_damaged() {
    TempDir dir;
    const At14 at;
    MapSpec spec;
    spec.tiles[at.id()] = layer("roads", {{2, {{"kind", "path"}}, {}, {{0, 0}, {4096, 4096}, {100, 2000}}}});
    spec.leaves = true;
    std::vector<uint32_t> px(64 * 64);
    MapRaster out(px.data(), 64, 64, 64);
    std::mt19937 random(1);
    const Bytes good = pmtiles(spec);
    const auto draw = [&](const Bytes& bytes) {
        const auto path = dir.write("d.pmtiles", bytes);
        error_of([&] {
            MapRenderer map(path);
            map.draw(out, MapProjection(at.middle(), 15.0, 64, 64), 15.0, map_palette(false));
            map.map().attribution();
        });
    };
    for (size_t length = 0; length < good.size(); length += 3) {
        draw(Bytes(good.begin(), good.begin() + static_cast<std::ptrdiff_t>(length)));
    }
    for (int i = 0; i < 1500; ++i) {
        Bytes bytes = good;
        for (int n = 0; n < 3; ++n) bytes[random() % bytes.size()] = static_cast<uint8_t>(random());
        draw(bytes);
    }
    // The compressed data protect themselves, so damage tiles before packing, too.
    Bytes tile = spec.tiles[at.id()];
    Bytes names = layer("pois", {{1, {{"kind", "peak"}, {"name", "Top"}}, {{"elevation", 900}}, {{2000, 2000}}}});
    const Bytes street = layer("roads", {{2, {{"kind", "minor_road"}, {"name", "Street"}}, {}, {{0, 0}, {4096, 4096}}}});
    names.insert(names.end(), street.begin(), street.end());
    tile.insert(tile.end(), names.begin(), names.end());
    int refused = 0;
    for (int i = 0; i < 4000; ++i) {
        MapSpec damaged;
        Bytes bytes = tile;
        for (int n = 0; n < 2; ++n) bytes[random() % bytes.size()] = static_cast<uint8_t>(random());
        refused += !error_of([&] { MapTile::decode(bytes); }).empty();
        if (i % 4 == 0) {
            damaged.tiles[at.id()] = bytes;
            draw(pmtiles(damaged));
        }
    }
    CHECK(refused > 100 && refused < 4000);

    // One damaged tile is reported, the map stays usable.
    MapSpec half;
    half.tiles[at.id()] = {0x1a, 0x7f, 0x01};
    MapRenderer map(dir.write("h.pmtiles", pmtiles(half)));
    map.draw(out, MapProjection(at.middle(), 14.0, 64, 64), 14.0, map_palette(false));
    CHECK(map.error() == "truncated map data");
    CHECK(out.pixel(32, 32) == map_palette(false).background);
}

}  // namespace

int main() {
    test_tile_ids();
    test_file();
    test_refused_files();
    test_decode();
    test_raster();
    test_opacity();
    test_names();
    test_places_along();
    test_layers();
    test_stamp();
    test_projection();
    test_draw();
    test_library();
    test_damaged();
    std::printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
