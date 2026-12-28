/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "map_renderer.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <string_view>
#include <utility>

namespace model {
namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kMaxLatitude = 85.0511;  // where the square Web Mercator world ends
constexpr double kEquatorM = 40075016.686;

constexpr MapPalette kLight = {
    0xf5f2ea, 0xf3ecd2, 0xe8e2d4, 0xe9e2dc, 0xe3dae2, 0xdcecc4, 0xbfdca8, 0x94c4ec,
    0xd6b896, 0xc2996b, 0x4f97d8, 0xb8a898,
    0x8c8073, 0x505050, 0xffffff, 0x735947, 0xffffff, 0xf2b859, 0xe07359,
    0xffffff, {0xd91a1a, 0x1a4dd9, 0x008c33, 0xf2cc00, 0xbf1a99}};

constexpr MapPalette kDark = {
    0x15191d, 0x201f18, 0x242422, 0x25282d, 0x2a2630, 0x1b2a19, 0x173519, 0x1d4a70,
    0x4a3d30, 0x7a6248, 0x4286c0, 0x565c64,
    0x0a0c0e, 0xa0a4a8, 0x15191d, 0xb0967a, 0xa3abb4, 0xc79a48, 0xc76a4c,
    0x0a0c0e, {0xf04848, 0x5a8cff, 0x2fbf62, 0xf2cc00, 0xd65ab8}};

// Draws the parts of the placed tiles in one shape after the other.
class Painter {
public:
    template <typename Tiles>
    Painter(MapRaster& out, const Tiles& tiles, float tile_size) : out_(out), size_(tile_size) {
        for (const auto& t : tiles) {
            tiles_.push_back({t.tile.get(), t.x, t.y});
        }
    }

    void fill(MapShape shape, uint32_t color) {
        const float scale = size_ / MapTile::kExtent;
        const bool any = each([shape](const MapTile::Part& p) { return p.shape == shape; },
             [&](const MapTile::Part& p, const int16_t* q, float ox, float oy) {
                 if (static_cast<float>(p.x1 - p.x0) * scale < kTiny && static_cast<float>(p.y1 - p.y0) * scale < kTiny) {
                     return;
                 }
                 const float first_x = ox + static_cast<float>(q[0]) * scale;
                 const float first_y = oy + static_cast<float>(q[1]) * scale;
                 float last_x = first_x;
                 float last_y = first_y;
                 for (uint32_t i = 1; i < p.count; ++i) {
                     const float x = ox + static_cast<float>(q[2 * i]) * scale;
                     const float y = oy + static_cast<float>(q[2 * i + 1]) * scale;
                     if (i + 1 < p.count && std::fabs(x - last_x) + std::fabs(y - last_y) < kTiny) {
                         continue;
                     }
                     out_.edge(last_x, last_y, x, y);
                     last_x = x;
                     last_y = y;
                 }
                 out_.edge(last_x, last_y, first_x, first_y);
             });
        if (any) {
            out_.paint(color);
        }
    }

    void line(MapShape shape, uint32_t color, float width) {
        line([shape](const MapTile::Part& p) { return p.shape == shape; }, color, width);
    }

    // on, off, phase: dashes in pixels; off = 0 draws a full line.
    template <typename Filter>
    void line(Filter filter, uint32_t color, float width, float on = 0.0f, float off = 0.0f, float phase = 0.0f) {
        const float scale = size_ / MapTile::kExtent;
        const float half = width / 2.0f;
        const bool any = each(filter, [&](const MapTile::Part& p, const int16_t* q, float ox, float oy) {
            const float period = on + off;
            float at = off > 0.0f ? std::fmod(phase + 100.0f * period, period) : 0.0f;
            float last_x = ox + static_cast<float>(q[0]) * scale;
            float last_y = oy + static_cast<float>(q[1]) * scale;
            for (uint32_t i = 1; i < p.count; ++i) {
                const float x = ox + static_cast<float>(q[2 * i]) * scale;
                const float y = oy + static_cast<float>(q[2 * i + 1]) * scale;
                const float dx = x - last_x;
                const float dy = y - last_y;
                const float squared = dx * dx + dy * dy;
                const bool end = i + 1 == p.count;
                if (!end && squared < 0.5f) {  // closer than 0.7 pixel
                    continue;
                }
                if (off <= 0.0f) {
                    segment(last_x, last_y, x, y, half, ox, oy);
                    if (width >= 2.0f && !end && x >= ox && y >= oy && x < ox + size_ && y < oy + size_) {
                        out_.dot(x, y, half);  // round join
                    }
                }
                else {
                    at = dashes(last_x, last_y, dx, dy, std::sqrt(squared), half, on, off, at, ox, oy);
                }
                last_x = x;
                last_y = y;
            }
        });
        if (any) {
            out_.paint(color);
        }
    }

private:
    static constexpr float kTiny = 0.4f;    // pixels
    static constexpr float kMargin = 6.0f;  // wider than half of any line

    struct Placed {
        const MapTile* tile;
        float x, y;
    };

    template <typename Filter, typename Draw>
    bool each(Filter filter, Draw draw) {
        const float scale = size_ / MapTile::kExtent;
        const float w = static_cast<float>(out_.width()) + kMargin;
        const float h = static_cast<float>(out_.height()) + kMargin;
        bool any = false;
        for (const auto& t : tiles_) {
            for (const auto& p : t.tile->parts) {
                if (!filter(p) || t.x + static_cast<float>(p.x1) * scale < -kMargin || t.x + static_cast<float>(p.x0) * scale > w ||
                    t.y + static_cast<float>(p.y1) * scale < -kMargin || t.y + static_cast<float>(p.y0) * scale > h) {
                    continue;
                }
                draw(p, &t.tile->points[static_cast<size_t>(p.start) * 2], t.x, t.y);
                any = true;
            }
        }
        return any;
    }

    // Tiles overlap a little at their borders: lines are cut there, or the
    // overlap would be drawn twice.
    void segment(float ax, float ay, float bx, float by, float half, float ox, float oy) {
        const float dx = bx - ax;
        const float dy = by - ay;
        float from = 0.0f;
        float to = 1.0f;
        const auto cut = [&](float d, float low, float high) {
            if (d == 0.0f) {
                return low <= 0.0f && high > 0.0f;
            }
            float u = low / d;
            float v = high / d;
            if (u > v) {
                std::swap(u, v);
            }
            from = std::max(from, u);
            to = std::min(to, v);
            return true;
        };
        if (cut(dx, ox - ax, ox + size_ - ax) && cut(dy, oy - ay, oy + size_ - ay) && from < to) {
            out_.stroke(ax + dx * from, ay + dy * from, ax + dx * to, ay + dy * to, half);
        }
    }

    // Returns the place in the pattern at the end of the piece.
    float dashes(float x, float y, float dx, float dy, float length, float half, float on, float off, float at,
                 float ox, float oy) {
        const float period = on + off;
        const bool visible = std::max(x, x + dx) > -kMargin && std::max(y, y + dy) > -kMargin &&
                             std::min(x, x + dx) < static_cast<float>(out_.width()) + kMargin &&
                             std::min(y, y + dy) < static_cast<float>(out_.height()) + kMargin;
        if (!visible) {
            return std::fmod(at + length, period);
        }
        for (float done = 0.0f; done < length;) {
            const float step = std::max(std::min((at < on ? on : period) - at, length - done), 1e-3f);
            if (at < on) {
                segment(x + dx * done / length, y + dy * done / length, x + dx * (done + step) / length,
                        y + dy * (done + step) / length, half, ox, oy);
            }
            done += step;
            at += step;
            if (at >= period - 1e-3f) {
                at = 0.0f;
            }
        }
        return at;
    }

    MapRaster& out_;
    float size_;
    std::vector<Placed> tiles_;
};

// Lowest zoom at which names of a kind are shown.
double label_zoom(MapLabelKind kind, int32_t rank, MapSymbol symbol) {
    switch (kind) {
        case MapLabelKind::City: return 0.0;
        case MapLabelKind::Town: return 9.0;
        case MapLabelKind::Village: return 12.0;
        case MapLabelKind::Peak: return rank >= 1000 ? 12.0 : 13.0;
        case MapLabelKind::Hamlet: return 13.0;
        case MapLabelKind::Hut: return 14.0;
        case MapLabelKind::Area:
        case MapLabelKind::Locality: return 15.0;
        case MapLabelKind::Poi: return map_symbol_style(symbol).zoom;
    }
    return MapRenderer::kMaxZoom + 1.0;
}

// Streets come in pieces from crossing to crossing: connects pieces of one name
// that go on in about the same direction, so that the name fits.
void join_lines(std::vector<MapRenderer::LineLabel>& labels) {
    std::map<std::string_view, std::vector<size_t>> by_name;
    for (size_t i = 0; i < labels.size(); ++i) {
        by_name[labels[i].text].push_back(i);
    }
    const auto direction = [](const MapPoint& from, const MapPoint& to) { return std::atan2(to.y - from.y, to.x - from.x); };
    for (const auto& [name, group] : by_name) {
        if (group.size() > 200) {  // no real street; keeps the search short
            continue;
        }
        for (const size_t first : group) {
            auto& line = labels[first].line;
            for (bool grown = line.size() >= 2; grown;) {
                grown = false;
                for (const size_t other : group) {
                    auto& next = labels[other].line;
                    if (other == first || next.size() < 2) {
                        continue;
                    }
                    for (int way = 0; way < 4 && !grown; ++way) {  // both ends of both lines
                        if (way & 1) std::reverse(next.begin(), next.end());
                        if (way == 2) std::reverse(line.begin(), line.end());
                        const MapPoint& end = line.back();
                        const MapPoint& start = next.front();
                        if (std::hypot(end.x - start.x, end.y - start.y) > 1.5) {
                            continue;
                        }
                        const double turn = std::remainder(direction(start, next[1]) - direction(line[line.size() - 2], end), 2.0 * kPi);
                        if (std::fabs(turn) < 0.6) {
                            line.insert(line.end(), next.begin() + 1, next.end());
                            next.clear();
                            grown = true;
                        }
                    }
                    if (grown) {
                        break;
                    }
                }
            }
        }
    }
    labels.erase(std::remove_if(labels.begin(), labels.end(), [](const auto& label) { return label.line.size() < 2; }),
                 labels.end());
}

}  // namespace

const MapPalette& map_palette(bool dark) {
    return dark ? kDark : kLight;
}

MapProjection::MapProjection(GeoPoint centre, double zoom, int width, int height)
    : world_(256.0 * std::exp2(zoom)) {
    const MapPoint middle = to_pixels(centre);
    left_ = middle.x - width / 2.0;
    top_ = middle.y - height / 2.0;
    metres_per_px_ = kEquatorM * std::cos(centre.latitude * kPi / 180.0) / world_;
}

MapPoint MapProjection::to_pixels(GeoPoint place) const {
    const double phi = std::clamp(place.latitude, -kMaxLatitude, kMaxLatitude) * kPi / 180.0;
    return {(place.longitude + 180.0) / 360.0 * world_ - left_,
            (1.0 - std::asinh(std::tan(phi)) / kPi) / 2.0 * world_ - top_};
}

GeoPoint MapProjection::to_place(MapPoint pixels) const {
    GeoPoint place;
    place.longitude = std::clamp((pixels.x + left_) / world_ * 360.0 - 180.0, -180.0, 180.0);
    place.latitude = std::atan(std::sinh(kPi * (1.0 - 2.0 * (pixels.y + top_) / world_))) * 180.0 / kPi;
    return place;
}

std::shared_ptr<const MapTile> MapRenderer::tile(int zoom, uint32_t x, uint32_t y) {
    const uint64_t id = PmTiles::tile_id(zoom, x, y);
    for (auto it = cache_.begin(); it != cache_.end(); ++it) {
        if (it->first == id) {
            cache_.splice(cache_.begin(), cache_, it);
            return cache_.front().second;
        }
    }
    std::shared_ptr<const MapTile> loaded;
    try {
        loaded = MapTile::decode(map_.tile(zoom, x, y));
    }
    catch (const MapError& e) {
        error_ = e.what();
        loaded = std::make_shared<const MapTile>();
    }
    cache_.emplace_front(id, loaded);
    if (cache_.size() > kCachedTiles) {
        cache_.pop_back();
    }
    return loaded;
}

void MapRenderer::draw(MapRaster& out, const MapProjection& projection, double zoom, const MapPalette& palette,
                       const MapLayers& layers) {
    const auto& header = map_.header();
    const int tile_zoom = std::clamp(static_cast<int>(std::floor(zoom + 1e-6)), header.min_zoom, header.max_zoom);
    const double size = 256.0 * std::exp2(zoom - tile_zoom);
    const auto count = static_cast<int64_t>(uint64_t{1} << tile_zoom);
    const auto index = [&](double pixels) { return static_cast<int64_t>(std::floor(pixels / size)); };

    placed_.clear();
    const int64_t last_x = std::min(count - 1, index(projection.left() + out.width()));
    const int64_t last_y = std::min(count - 1, index(projection.top() + out.height()));
    for (int64_t y = std::max<int64_t>(0, index(projection.top())); y <= last_y; ++y) {
        for (int64_t x = std::max<int64_t>(0, index(projection.left())); x <= last_x; ++x) {
            placed_.push_back({tile(tile_zoom, static_cast<uint32_t>(x), static_cast<uint32_t>(y)),
                               static_cast<float>(static_cast<double>(x) * size - projection.left()),
                               static_cast<float>(static_cast<double>(y) * size - projection.top())});
        }
    }

    const auto& c = palette;
    out.clear(c.background);
    Painter paint(out, placed_, static_cast<float>(size));
    paint.fill(MapShape::Farmland, c.farmland);
    paint.fill(MapShape::Barren, c.barren);
    paint.fill(MapShape::Urban, c.urban);
    paint.fill(MapShape::Special, c.special);
    paint.fill(MapShape::Grass, c.grass);
    paint.fill(MapShape::Forest, c.forest);
    paint.fill(MapShape::Water, c.water);
    if (layers.shows(MapLayer::Contours)) {
        if (zoom >= 13.0) {
            paint.line(MapShape::Contour, c.contour, 0.8f);
        }
        paint.line(MapShape::MainContour, c.main_contour, 1.0f);
    }
    paint.line(MapShape::Stream, c.stream, 1.0f);
    if (zoom >= 14.5 && layers.shows(MapLayer::Buildings)) {
        paint.fill(MapShape::Building, c.building);
    }

    const float g = static_cast<float>(std::clamp((zoom - 10.0) / 4.0, 0.35, 1.4));
    if (zoom >= 13.0) {
        paint.line([](const MapTile::Part& p) { return p.shape == MapShape::Path; }, c.path, 1.0f, 3.0f, 2.0f);
    }
    const bool minor = zoom >= 12.0;
    const bool service = zoom >= 15.0;
    if (service) {
        paint.line(MapShape::ServiceRoad, c.casing, 1.2f * g + 1.0f);
        paint.line(MapShape::ServiceRoad, c.minor_road, 1.2f * g);
    }
    if (minor) {
        paint.line(MapShape::MinorRoad, c.casing, 2.0f * g + 1.0f);
    }
    paint.line(MapShape::MajorRoad, c.casing, 3.0f * g + 1.0f);
    paint.line(MapShape::Highway, c.casing, 4.0f * g + 1.0f);
    if (minor) {
        paint.line(MapShape::MinorRoad, c.minor_road, 2.0f * g);
    }
    paint.line(MapShape::MajorRoad, c.major_road, 3.0f * g);
    paint.line(MapShape::Highway, c.highway, 4.0f * g);
    // Railways: the usual black line with light gaps.
    const auto rail = [](const MapTile::Part& p) { return p.shape == MapShape::Rail; };
    paint.line(rail, c.rail, zoom >= 14.0 ? 2.6f : 1.4f);
    if (zoom >= 14.0) {
        paint.line(rail, c.rail_gap, 1.2f, 5.0f, 5.0f);
    }

    if (layers.shows(MapLayer::Trails)) {
        // Marked trails; ways with several marks get dashes of each colour in turn.
        const float trail_width = static_cast<float>(std::clamp(1.0 + (zoom - 10.0) * 0.4, 1.0, 2.4));
        paint.line(MapShape::Hiking, c.mark_casing, trail_width + 1.6f);
        constexpr float kDash = 7.0f;
        for (uint8_t mark = 0; mark < c.marks.size(); ++mark) {
            const auto trail = [mark](int shared, int index) {
                return [mark, shared, index](const MapTile::Part& p) {
                    return p.shape == MapShape::Hiking && p.mark == mark && p.shared == shared && p.index == index;
                };
            };
            paint.line(trail(1, 0), c.marks[mark], trail_width);
            for (int shared = 2; shared <= 4; ++shared) {
                for (int i = 0; i < shared; ++i) {
                    paint.line(trail(shared, i), c.marks[mark], trail_width, kDash, kDash * static_cast<float>(shared - 1),
                               -kDash * static_cast<float>(i));
                }
            }
        }
    }
    collect_labels(out, zoom, layers);
    collect_line_labels(out, zoom, layers);
    placed_.clear();
}

void MapRenderer::collect_labels(const MapRaster& out, double zoom, const MapLayers& layers) {
    labels_.clear();
    if (placed_.empty()) {
        return;
    }
    const auto& header = map_.header();
    const int tile_zoom = std::clamp(static_cast<int>(std::floor(zoom + 1e-6)), header.min_zoom, header.max_zoom);
    const float scale = static_cast<float>(256.0 * std::exp2(zoom - tile_zoom) / MapTile::kExtent);
    for (const auto& t : placed_) {
        for (const auto& label : t.tile->labels) {
            const float x = t.x + static_cast<float>(label.x) * scale;
            const float y = t.y + static_cast<float>(label.y) * scale;
            if (!layers.shows(label.symbol) || zoom + 1e-6 < label_zoom(label.kind, label.rank, label.symbol) || x < 0.0f || y < 0.0f ||
                x >= static_cast<float>(out.width()) || y >= static_cast<float>(out.height())) {
                continue;
            }
            labels_.push_back({x, y, label.kind, label.rank, label.symbol, label.text});
        }
    }
    std::stable_sort(labels_.begin(), labels_.end(), [](const Label& a, const Label& b) {
        return a.kind != b.kind ? a.kind < b.kind : a.rank > b.rank;
    });
}

void MapRenderer::collect_line_labels(const MapRaster& out, double zoom, const MapLayers& layers) {
    line_labels_.clear();
    if (placed_.empty()) {
        return;
    }
    const auto& header = map_.header();
    const int tile_zoom = std::clamp(static_cast<int>(std::floor(zoom + 1e-6)), header.min_zoom, header.max_zoom);
    const double scale = 256.0 * std::exp2(zoom - tile_zoom) / MapTile::kExtent;
    const auto first_zoom = [](MapShape shape) {
        switch (shape) {
            case MapShape::Highway:
            case MapShape::MajorRoad: return 14.0;
            case MapShape::Stream: return 14.0;
            case MapShape::MainContour: return 14.0;
            case MapShape::MinorRoad:
            case MapShape::Path: return 15.0;
            case MapShape::ServiceRoad: return 16.0;
            default: return kMaxZoom + 1.0;
        }
    };
    for (const auto& t : placed_) {
        for (const auto& p : t.tile->parts) {
            const auto layer = p.shape == MapShape::MainContour ? MapLayer::Contours : MapLayer::Names;
            if (p.name == 0 || !layers.shows(layer) || zoom + 1e-6 < first_zoom(p.shape) || t.x + p.x1 * scale < 0.0 || t.y + p.y1 * scale < 0.0 ||
                t.x + p.x0 * scale > out.width() || t.y + p.y0 * scale > out.height()) {
                continue;
            }
            LineLabel label;
            label.shape = p.shape;
            label.text = t.tile->names[p.name];
            const int16_t* q = &t.tile->points[static_cast<size_t>(p.start) * 2];
            label.line.reserve(p.count);
            for (uint32_t i = 0; i < p.count; ++i) {
                label.line.push_back({t.x + q[2 * i] * scale, t.y + q[2 * i + 1] * scale});
            }
            line_labels_.push_back(std::move(label));
        }
    }
    join_lines(line_labels_);
    for (auto& label : line_labels_) {
        for (size_t i = 1; i < label.line.size(); ++i) {
            label.length += std::hypot(label.line[i].x - label.line[i - 1].x, label.line[i].y - label.line[i - 1].y);
        }
    }
    std::stable_sort(line_labels_.begin(), line_labels_.end(), [](const LineLabel& a, const LineLabel& b) {
        const auto order = [](MapShape shape) {  // roads by size; then water, contours last
            return shape == MapShape::MainContour ? 100 : shape == MapShape::Stream ? 50 : static_cast<int>(shape);
        };
        return order(a.shape) != order(b.shape) ? order(a.shape) < order(b.shape) : a.length > b.length;
    });
}

std::vector<MapTextPlace> places_along(const std::vector<MapPoint>& line, double width, int picture_width,
                                       int picture_height) {
    constexpr double kStep = 10.0;
    constexpr double kMaxBend = 3.0;  // pixels off the straight line
    std::vector<MapTextPlace> places;
    if (line.size() < 2 || width <= 0.0) {
        return places;
    }
    std::vector<double> at{0.0};  // length up to each point
    for (size_t i = 1; i < line.size(); ++i) {
        at.push_back(at.back() + std::hypot(line[i].x - line[i - 1].x, line[i].y - line[i - 1].y));
    }
    const double length = at.back();
    // Short streets may be up to 40 % shorter than their name.
    const double span = std::min(width, length);
    if (span < width * 0.6 || !(span > 0.0)) {
        return places;
    }
    const auto point = [&](double s) {
        const size_t i = std::clamp<size_t>(static_cast<size_t>(std::upper_bound(at.begin(), at.end(), s) - at.begin()), 1, line.size() - 1);
        const double piece = at[i] - at[i - 1];
        const double f = piece > 0.0 ? std::clamp((s - at[i - 1]) / piece, 0.0, 1.0) : 0.0;
        return MapPoint{line[i - 1].x + (line[i].x - line[i - 1].x) * f, line[i - 1].y + (line[i].y - line[i - 1].y) * f};
    };
    const double middle = (length - span) / 2.0;
    const int steps = static_cast<int>(std::min(middle / kStep, 200.0));
    for (int n = 0; n <= 2 * steps; ++n) {  // 0, +1, -1, +2, -2, ...
        const double start = middle + (n % 2 ? 1 : -1) * ((n + 1) / 2) * kStep;
        const MapPoint a = point(start);
        const MapPoint b = point(start + span);
        const double dx = b.x - a.x;
        const double dy = b.y - a.y;
        const double chord = std::hypot(dx, dy);
        if (chord < span * 0.9) {
            continue;
        }
        MapTextPlace place;
        place.middle = {(a.x + b.x) / 2.0, (a.y + b.y) / 2.0};
        bool straight = true;
        double offset = 0.0;
        for (int k = 1; k < 8 && straight; ++k) {
            const MapPoint p = point(start + span * k / 8.0);
            const double bend = (dx * (p.y - a.y) - dy * (p.x - a.x)) / chord;
            straight = std::fabs(bend) <= kMaxBend;
            offset += bend / 7.0;
        }
        if (!straight) {
            continue;
        }
        place.middle.x -= dy / chord * offset;
        place.middle.y += dx / chord * offset;
        place.angle = std::atan2(dy, dx);
        if (place.angle > kPi / 2.0) place.angle -= kPi;
        if (place.angle <= -kPi / 2.0) place.angle += kPi;
        const double reach_x = std::fabs(std::cos(place.angle)) * width / 2.0 + 4.0;
        const double reach_y = std::fabs(std::sin(place.angle)) * width / 2.0 + 4.0;
        if (place.middle.x < reach_x || place.middle.y < reach_y || place.middle.x > picture_width - reach_x ||
            place.middle.y > picture_height - reach_y) {
            continue;
        }
        places.push_back(place);
    }
    return places;
}

}  // namespace model
