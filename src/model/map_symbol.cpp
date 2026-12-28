/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "map_symbol.h"

#include "map_raster.h"

#include <array>
#include <cmath>

namespace model {
namespace {

constexpr uint32_t kTile = 0xffffff;

// In the order of MapSymbol.
constexpr MapSymbolStyle kStyles[] = {
    {0, 0, 99, 0, {}},
    {0x6b3f16, 0xe0b48a, 12, 100, {}},  // Peak: a triangle
    {0xa02a14, 0xff9d8a, 14, 95, {"...#...", "..###..", ".#####.", "#######", ".##.##.", ".##.##.", ".##.##."}},
    {0x1f4fa8, 0x8fb4ff, 13, 90, {".#####.", ".#...#.", ".#...#.", ".#####.", ".#.#.#.", ".#####.", "#.....#"}},
    {0xc01818, 0xff8a8a, 14, 85, {"#.....#", "#.....#", "#.....#", "#######", "#.....#", "#.....#", "#.....#"}},
    {0x7a4a1c, 0xdcae7c, 14, 80, {"#.#.#.#", "#######", ".#####.", ".#####.", ".##.##.", ".##.##.", ".##.##."}},
    {0x1c6b3a, 0x7fd6a0, 14, 78, {"...#...", "..###..", ".#.#.#.", "...#...", "..###..", ".##.##.", "##...##"}},
    {0x4b3a78, 0xc0aef2, 15, 70, {"...#...", ".#####.", "...#...", "...#...", "..###..", ".#####.", ".#####."}},
    {0x1c6b3a, 0x7fd6a0, 14, 75, {"...#...", "...#...", "..###..", "..#.#..", ".##.##.", ".#...#.", "##...##"}},
    {0x8a2a78, 0xeaa0dc, 15, 65, {"#......", "#######", ".#.#.#.", ".#####.", ".#.....", ".#####.", "..#..#."}},
    {0x7a5a10, 0xe2c474, 15, 60, {"...#...", ".#####.", "#######", ".#####.", ".#...##", ".#####.", "......#"}},
    {0x46505c, 0xb9c3cf, 15, 55, {"...#...", ".#####.", "#######", ".#.#.#.", ".#.#.#.", ".#.#.#.", "#######"}},
    {0x9c3d58, 0xf5a3ba, 15, 50, {"#......", "#......", "#.#....", "#######", "#######", "#.....#", "#.....#"}},
    {0x2c7040, 0x8ed3a2, 15, 48, {"..###..", ".#.#.#.", "#..#..#", "#######", "#..#..#", ".#.#.#.", "..###.."}},
    {0x7a4a1c, 0xdcae7c, 15, 52, {"...#...", "..###..", ".#####.", "#######", ".#.#.#.", ".#.#.#.", "#######"}},
    {0x46505c, 0xb9c3cf, 15, 45, {"####...", "#..#.#.", "#..#..#", "####..#", "####..#", "####.#.", "####..."}},
    {0xc01818, 0xff8a8a, 15, 58, {"..###..", "..###..", "#######", "#######", "#######", "..###..", "..###.."}},
    {0xa8560a, 0xffbc7a, 16, 40, {"#.#..##", "#.#..##", "###..##", ".#...##", ".#....#", ".#....#", ".#....#"}},
    {0x1f4fa8, 0x8fb4ff, 16, 42, {".#####.", "#######", "#.....#", "#.....#", "#######", "#.###.#", ".#...#."}},
    {0x1b6d9c, 0x86cdf5, 15, 44, {"...#...", "...#...", "..###..", ".#####.", ".#####.", ".#####.", "..###.."}},
    {0x1f4fa8, 0x8fb4ff, 16, 20, {".####..", ".#..##.", ".#...#.", ".#..##.", ".####..", ".#.....", ".#....."}},
    {0x1c6b3a, 0x7fd6a0, 15, 72, {"...#...", ".#####.", ".######", ".#####.", "...#...", "...#...", "...#..."}},
    {0x505860, 0xb0b8c2, 17, 10, {}},  // Other: a dot
};
static_assert(sizeof(kStyles) / sizeof(kStyles[0]) == static_cast<size_t>(MapSymbol::Other) + 1);

struct Kind {
    std::string_view name;
    MapSymbol symbol;
};
constexpr Kind kKinds[] = {
    {"alpine_hut", MapSymbol::Hut}, {"wilderness_hut", MapSymbol::Hut}, {"chalet", MapSymbol::Hut}, {"shelter", MapSymbol::Hut},
    {"station", MapSymbol::Station}, {"halt", MapSymbol::Station},
    {"bus_station", MapSymbol::Bus}, {"bus_stop", MapSymbol::Bus}, {"tram_stop", MapSymbol::Bus}, {"platform", MapSymbol::Bus},
    {"hospital", MapSymbol::Hospital},
    {"clinic", MapSymbol::Medical}, {"doctors", MapSymbol::Medical}, {"pharmacy", MapSymbol::Medical}, {"dentist", MapSymbol::Medical},
    {"castle", MapSymbol::Castle}, {"ruins", MapSymbol::Castle}, {"fort", MapSymbol::Castle}, {"city_gate", MapSymbol::Castle},
    {"viewpoint", MapSymbol::View}, {"observation", MapSymbol::View}, {"tower", MapSymbol::View},
    {"place_of_worship", MapSymbol::Church}, {"monastery", MapSymbol::Church}, {"chapel", MapSymbol::Church},
    {"wayside_cross", MapSymbol::Church}, {"wayside_shrine", MapSymbol::Church},
    {"camp_site", MapSymbol::Camp}, {"caravan_site", MapSymbol::Camp},
    {"supermarket", MapSymbol::Shop}, {"mall", MapSymbol::Shop}, {"department_store", MapSymbol::Shop},
    {"convenience", MapSymbol::Shop}, {"marketplace", MapSymbol::Shop}, {"bakery", MapSymbol::Shop},
    {"school", MapSymbol::School}, {"kindergarten", MapSymbol::School}, {"university", MapSymbol::School},
    {"college", MapSymbol::School}, {"library", MapSymbol::School},
    {"townhall", MapSymbol::Civic}, {"post_office", MapSymbol::Civic}, {"police", MapSymbol::Civic},
    {"fire_station", MapSymbol::Civic}, {"courthouse", MapSymbol::Civic}, {"prison", MapSymbol::Civic},
    {"hotel", MapSymbol::Lodging}, {"guest_house", MapSymbol::Lodging}, {"hostel", MapSymbol::Lodging}, {"motel", MapSymbol::Lodging},
    {"stadium", MapSymbol::Sport}, {"sports_centre", MapSymbol::Sport}, {"sports_hall", MapSymbol::Sport},
    {"pitch", MapSymbol::Sport}, {"water_park", MapSymbol::Sport}, {"swimming_pool", MapSymbol::Sport},
    {"museum", MapSymbol::Culture}, {"theatre", MapSymbol::Culture}, {"cinema", MapSymbol::Culture},
    {"arts_centre", MapSymbol::Culture}, {"exhibition_centre", MapSymbol::Culture}, {"attraction", MapSymbol::Culture},
    {"monument", MapSymbol::Culture}, {"memorial", MapSymbol::Culture},
    {"fuel", MapSymbol::Fuel}, {"charging_station", MapSymbol::Fuel},
    {"restaurant", MapSymbol::Food}, {"cafe", MapSymbol::Food}, {"pub", MapSymbol::Food}, {"bar", MapSymbol::Food},
    {"fast_food", MapSymbol::Food}, {"biergarten", MapSymbol::Food},
    {"spring", MapSymbol::WaterSource}, {"drinking_water", MapSymbol::WaterSource}, {"waterfall", MapSymbol::WaterSource},
    {"parking", MapSymbol::Parking},
    {"information", MapSymbol::Guidepost}, {"guidepost", MapSymbol::Guidepost},
};

}  // namespace

MapSymbol map_symbol(std::string_view kind) {
    for (const auto& k : kKinds) {
        if (k.name == kind) {
            return k.symbol;
        }
    }
    return MapSymbol::Other;
}

const MapSymbolStyle& map_symbol_style(MapSymbol symbol) {
    return kStyles[static_cast<size_t>(symbol)];
}

int map_symbol_radius(MapSymbol symbol) {
    return symbol == MapSymbol::None ? 0 : symbol == MapSymbol::Other ? 3 : symbol == MapSymbol::Peak ? 5 : 6;
}

void draw_map_symbol(MapRaster& out, MapSymbol symbol, float x, float y, bool dark) {
    const auto& style = map_symbol_style(symbol);
    const uint32_t halo = dark ? 0x0a0c0e : 0xffffff;
    if (symbol == MapSymbol::None) {
        return;
    }
    if (symbol == MapSymbol::Other || symbol == MapSymbol::Peak) {
        for (const float grow : {1.2f, 0.0f}) {
            if (symbol == MapSymbol::Other) {
                out.dot(x, y, 2.2f + grow);
            }
            else {
                const float r = 3.4f + grow;
                out.edge(x, y - r, x - r, y + r * 0.8f);
                out.edge(x - r, y + r * 0.8f, x + r, y + r * 0.8f);
                out.edge(x + r, y + r * 0.8f, x, y - r);
            }
            out.paint(grow > 0.0f ? halo : dark ? style.dark : style.light);
        }
        return;
    }
    // Pictures stay on whole pixels, or they would blur.
    const float cx = std::floor(x) + 0.5f;
    const float cy = std::floor(y) + 0.5f;
    out.stroke(cx - 6.5f, cy, cx + 6.5f, cy, 6.5f);
    out.paint(halo);
    out.stroke(cx - 5.5f, cy, cx + 5.5f, cy, 5.5f);
    out.paint(style.light);
    for (int row = 0; row < 7; ++row) {
        for (int column = 0; column < 7; ++column) {
            if (style.picture[row][column] == '#') {
                out.set(static_cast<int>(cx) - 3 + column, static_cast<int>(cy) - 3 + row, kTile);
            }
        }
    }
}

}  // namespace model
