/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "gnss/map_page.h"

#include "gnss_geo.h"
#include "gnss_viewmodel.h"
#include "logger.h"
#include "track_sketch.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <utility>

namespace gnssui {
namespace {

constexpr int kMapWidth = kWidth;
constexpr int kMapHeight = kContentHeight;
constexpr int kMinZoom = 6;
constexpr int kMaxZoom = 19;  // 0.2 m per pixel: to compare the position with a wall
constexpr int kCreditsHeight = 14;
constexpr size_t kMaxLabels = 40;
constexpr double kPi = 3.14159265358979323846;

constexpr uint32_t kMarkerColor = 0x1a73e8;
constexpr uint32_t kMarkerOldColor = 0x808890;  // no fix now, last position
constexpr uint32_t kRecordedColor = 0xe0102a;   // with a white edge, unlike the red trails
constexpr uint32_t kTrackColor = 0x9b30e0;      // none of the trail and road colours

uint32_t halo_color(bool dark) { return dark ? 0x0a0c0e : 0xffffff; }
uint32_t ink_color(bool dark) { return dark ? 0xe8ebef : 0x202428; }

uint32_t label_color(const model::MapRenderer::Label& label, bool dark) {
    if (label.symbol != model::MapSymbol::None) {
        const auto& style = model::map_symbol_style(label.symbol);
        return dark ? style.dark : style.light;
    }
    switch (label.kind) {
        case model::MapLabelKind::Area: return dark ? 0x9fd08f : 0x2f6b2a;
        case model::MapLabelKind::Locality:
        case model::MapLabelKind::Hamlet: return dark ? 0xb4bcc6 : 0x4a5058;
        default: return ink_color(dark);
    }
}

// Names of institutions can be longer than the picture is wide.
std::string shorten(const std::string& name) {
    constexpr int kMost = 26;
    int letters = 0;
    size_t cut = 0;
    for (size_t i = 0; i < name.size(); ++i) {
        if ((static_cast<uint8_t>(name[i]) & 0xc0) != 0x80 && letters++ == kMost - 1) {
            cut = i;
        }
    }
    return letters > kMost ? name.substr(0, cut) + "…" : name;
}

uint32_t line_color(model::MapShape shape, bool dark) {
    switch (shape) {
        case model::MapShape::Stream: return dark ? 0x7cc0f5 : 0x1c5f9e;
        case model::MapShape::MainContour: return dark ? 0xc09a72 : 0x94683a;
        default: return ink_color(dark);
    }
}

std::string scale_text(double metres) {
    char text[24];
    std::snprintf(text, sizeof(text), metres >= 1000.0 ? "%.0f km" : "%.0f m", metres >= 1000.0 ? metres / 1000.0 : metres);
    return text;
}

}  // namespace

MapPage::~MapPage() {
    if (pictures_ > 0) {
        LOG_INFO("map: {} pictures drawn, average {:.0f} ms, longest {:.0f} ms", pictures_, draw_ms_ / pictures_, longest_ms_);
    }
    if (canvas_) {
        lv_obj_remove_event_cb_with_user_data(canvas_, delete_cb, this);
        lv_obj_delete(canvas_);
    }
    if (buffer_) {
        lv_draw_buf_destroy(buffer_);
    }
}

void MapPage::delete_cb(lv_event_t* event) {
    if (auto* self = static_cast<MapPage*>(lv_event_get_user_data(event))) {
        self->canvas_ = nullptr;
        self->menu_ = nullptr;  // both have the same parent
    }
}

void MapPage::build(lv_obj_t* parent, UiContext& ui) {
    const std::string directory = model::MapLibrary::default_directory();
    library_.scan(directory);
    for (const auto& problem : library_.problems()) {
        LOG_WARN("map not usable: {}", problem);
    }
    usable_ = !library_.files().empty();
    opened_at_ = lv_tick_get();
    set_help();

    if (!usable_) {
        const auto& problems = library_.problems();
        auto* title = make_label(parent, ui.fonts.title, ui.colors.warn, problems.empty() ? "NO MAP" : "MAP NOT USABLE");
        lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 22);
        const std::string text = (problems.empty() ? "No map file in " + shorten_home(directory) : problems.front()) +
                                 "\nPut a vector map (.pmtiles) there and open this page again.";
        auto* detail = make_label(parent, ui.fonts.body, ui.colors.text, text.c_str());
        lv_obj_set_width(detail, kWidth - 24);
        lv_label_set_long_mode(detail, LV_LABEL_LONG_WRAP);
        lv_obj_set_style_text_align(detail, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_align(detail, LV_ALIGN_TOP_MID, 0, 46);
        return;
    }

    buffer_ = lv_draw_buf_create(kMapWidth, kMapHeight, LV_COLOR_FORMAT_XRGB8888, 0);
    canvas_ = lv_canvas_create(parent);
    lv_obj_set_pos(canvas_, 0, 0);
    if (buffer_) {
        lv_canvas_set_draw_buf(canvas_, buffer_);
        raster_ = std::make_unique<model::MapRaster>(reinterpret_cast<uint32_t*>(buffer_->data), kMapWidth, kMapHeight,
                                                     static_cast<int>(buffer_->header.stride / sizeof(uint32_t)));
    }
    // The canvas may be deleted with its parent before this page.
    lv_obj_add_event_cb(canvas_, delete_cb, LV_EVENT_DELETE, this);
    update(ui);
}

void MapPage::set_help() {
    // One line of the help must do for the credits.
    std::string short_credits = credits_;
    const std::string osm = "OpenStreetMap contributors";
    const auto at = short_credits.find(osm);
    if (at != std::string::npos) {
        short_credits.replace(at, osm.size(), "OpenStreetMap");
    }
    help_ = "Violet: your way, red: recorded. Ring, ±: accuracy.\n"
            "6 7  zoom    F X  move, then also Z C; Esc: back\n"
            "Enter  choose what is shown\n" + short_credits;
}

MapPage::Scene MapPage::make_scene(UiContext& ui) const {
    const auto& state = ui.gnss.state();
    const auto& sketch = ui.gnss.track_sketch();
    Scene scene;
    scene.zoom = ui.settings.map_zoom;
    scene.layers = ui.settings.map_layers;
    scene.moved = ui.settings.map_moved;
    scene.has_fix = state.has_fix() && ui.gnss.data_state() == viewmodel::DataState::Receiving;
    scene.course = ui.gnss.course_deg();
    scene.track_points = sketch.points().size();
    scene.track_joined = sketch.joined();
    scene.recording = ui.gnss.track_recording();
    scene.error_m = scene.has_fix ? model::horizontal_error_m(state) : model::kNaN;
    if (scene.has_fix) {
        scene.position = {state.latitude, state.longitude};
        scene.has_position = true;
    }
    else if (sketch.has_position()) {
        scene.position = {sketch.latitude(sketch.position()), sketch.longitude(sketch.position())};
        scene.has_position = true;
    }
    if (scene.moved) {
        scene.centre = {ui.settings.map_latitude, ui.settings.map_longitude};
    }
    else if (scene.has_position) {
        scene.centre = scene.position;
    }
    else {
        const auto& area = library_.files().front().header;
        scene.centre = {(area.south + area.north) / 2.0, (area.west + area.east) / 2.0};
    }

    if (scene.moved) {
        scene.note = "MOVE";
        if (scene.has_position) {
            const auto way = model::geodesic(scene.position.latitude, scene.position.longitude, scene.centre.latitude,
                                             scene.centre.longitude);
            if (way.distance_m >= 1.0) {
                scene.note = format_distance(way.distance_m) + " " + model::cardinal_16(way.initial_bearing_deg);
            }
        }
    }
    else if (!scene.has_fix) {
        scene.note = scene.has_position ? "No fix, last position" : "Waiting for a fix";
    }
    else if (!std::isnan(scene.error_m)) {
        // Also as a number: a good fix has a ring smaller than the marker.
        char text[24];
        std::snprintf(text, sizeof(text), scene.error_m < 0.95 ? "±%.1f m" : "±%.0f m", scene.error_m);
        scene.note = text;
    }
    return scene;
}

bool MapPage::differs(const Scene& s) const {
    if (!drawn_once_ || s.zoom != drawn_.zoom || s.moved != drawn_.moved || s.has_position != drawn_.has_position ||
        s.has_fix != drawn_.has_fix || s.credits != drawn_.credits || s.note != drawn_.note ||
        s.track_points != drawn_.track_points || s.track_joined != drawn_.track_joined || s.recording != drawn_.recording ||
        std::isnan(s.error_m) != std::isnan(drawn_.error_m) || !(s.layers == drawn_.layers) || std::isnan(s.course) != std::isnan(drawn_.course)) {
        return true;
    }
    if (std::fabs(std::remainder(s.course - drawn_.course, 360.0)) >= 3.0) {  // false for NaN
        return true;
    }
    const model::MapProjection projection(drawn_.centre, drawn_.zoom, kMapWidth, kMapHeight);
    if (std::fabs(s.error_m - drawn_.error_m) >= 1.5 * projection.metres_per_px()) {  // false for NaN
        return true;
    }
    const auto moved = [&](const model::GeoPoint& a, const model::GeoPoint& b) {
        const auto p = projection.to_pixels(a);
        const auto q = projection.to_pixels(b);
        return std::hypot(p.x - q.x, p.y - q.y) >= 1.0;
    };
    return moved(s.centre, drawn_.centre) || (s.has_position && moved(s.position, drawn_.position));
}

void MapPage::choose_map(Scene& scene) {
    const auto* file = library_.best_for(scene.centre.latitude, scene.centre.longitude);
    if (!file) {
        renderer_.reset();
        opened_path_.clear();
        scene.note = "No map of this place" + (scene.moved ? "  " + scene.note : std::string());
        return;
    }
    if (file->path != opened_path_) {
        renderer_.reset();
        opened_path_ = file->path;
        open_error_.clear();
        try {
            renderer_ = std::make_unique<model::MapRenderer>(file->path);
            LOG_INFO("map: {} (zoom {} to {})", file->name, file->header.min_zoom, file->header.max_zoom);
        }
        catch (const model::MapError& e) {
            open_error_ = file->name + ": " + e.what();
            LOG_WARN("map not usable: {}", open_error_);
        }
        credits_.clear();
        if (renderer_) {
            try {
                credits_ = renderer_->map().attribution();
            }
            catch (const model::MapError& e) {
                LOG_WARN("map without credits: {}: {}", file->name, e.what());
            }
            if (credits_.empty()) {
                credits_ = "© OpenStreetMap contributors";
            }
        }
        set_help();
    }
    if (!renderer_) {
        scene.note = open_error_;
    }
}

bool MapPage::is_free(const Box& box) const {
    return std::none_of(taken_.begin(), taken_.end(), [&box](const Box& other) {
        return box.x1 < other.x2 && other.x1 < box.x2 && box.y1 < other.y2 && other.y1 < box.y2;
    });
}

bool MapPage::reserve_along(const model::MapTextPlace& place, double width) {
    // A row of squares instead of one large box around slanted text.
    const double half = std::max(0.0, width / 2.0 - 5.0);
    const int count = std::max(1, static_cast<int>(std::ceil(2.0 * half / 8.0)));
    std::vector<Box> row;
    for (int i = 0; i <= count; ++i) {
        const double at = -half + 2.0 * half * i / count;
        const int x = static_cast<int>(std::lround(place.middle.x + std::cos(place.angle) * at));
        const int y = static_cast<int>(std::lround(place.middle.y + std::sin(place.angle) * at));
        row.push_back({x - 5, y - 5, x + 5, y + 5});
        if (!is_free(row.back())) {
            return false;
        }
    }
    taken_.insert(taken_.end(), row.begin(), row.end());
    return true;
}

// Chooses the names and symbols that fit, most important first; the text comes last.
void MapPage::place_labels(UiContext& ui) {
    if (!renderer_) {
        return;
    }
    const auto& labels = renderer_->labels();
    const auto up_to = [&](size_t from, model::MapLabelKind last) {
        while (from < labels.size() && labels[from].kind <= last) {
            ++from;
        }
        return from;
    };
    const size_t huts = up_to(0, model::MapLabelKind::Hut);
    const size_t pois = up_to(huts, model::MapLabelKind::Poi);
    const auto points = [&](size_t from, size_t to) {
        for (size_t i = from; i < to; ++i) place_label(labels[i], ui);
    };
    points(0, huts);
    place_line_labels(model::MapShape::MajorRoad, 6, ui);
    // Some symbols get their names before the small streets, but not all space.
    points(huts, std::min(pois, huts + 12));
    place_line_labels(model::MapShape::Path, 14, ui);
    place_line_labels(model::MapShape::Stream, 3, ui);
    points(std::min(pois, huts + 12), labels.size());
    place_line_labels(model::MapShape::MainContour, 4, ui);
}

void MapPage::place_label(const model::MapRenderer::Label& label, UiContext& ui) {
    if (texts_.size() >= kMaxLabels) {
        return;
    }
    const int x = static_cast<int>(label.x);
    const int y = static_cast<int>(label.y);
    const int symbol = model::map_symbol_radius(label.symbol);
    if (symbol) {
        const Box box{x - symbol, y - symbol, x + symbol, y + symbol};
        if (!is_free(box)) {
            return;
        }
        taken_.push_back(box);
        symbols_.push_back(&label);
    }
    // Once per picture: large areas and institutions come as several points.
    if (label.text.empty() || !named_.insert(label.text).second) {
        return;
    }
    const std::string text = shorten(label.text);
    const auto& stamp = map_text_.get(ui.fonts.map, text);
    const int width = stamp.width;
    const int half = stamp.height / 2;
    // Beside the symbol, else above or below it, there moved sideways into the picture.
    const int gap = symbol ? symbol + 1 : 0;
    const int away = symbol ? symbol : 9;  // also past the position marker
    const int centred = std::clamp(x - width / 2, 0, std::max(0, kMapWidth - width));
    const std::pair<int, int> places[] = {
        {symbol ? x + gap : x - width / 2, y},
        {symbol ? x - gap - width : centred, y},
        {centred, y - away - half + 1},
        {centred, y + away + half - 1},
    };
    for (const auto& [left, middle] : places) {
        if (left < 0 || left + width > kMapWidth || middle - half < 0 || middle + half > kMapHeight) {
            continue;  // no cut names
        }
        const Box box{left, middle - half + 2, left + width, middle + half - 2};
        if (is_free(box)) {
            taken_.push_back(box);
            texts_.push_back({left + width / 2.0f, static_cast<float>(middle), 0.0f, text, label_color(label, ui.dark)});
            return;
        }
    }
    named_.erase(label.text);
}

// Names of lines from the last placed kind up to `last`.
void MapPage::place_line_labels(model::MapShape last, size_t most, UiContext& ui) {
    const auto wanted = [last](model::MapShape shape) {
        switch (shape) {
            case model::MapShape::Highway:
            case model::MapShape::MajorRoad: return last == model::MapShape::MajorRoad;
            case model::MapShape::Stream:
            case model::MapShape::MainContour: return shape == last;
            default: return last == model::MapShape::Path;
        }
    };
    size_t count = 0;
    for (const auto& label : renderer_->line_labels()) {
        if (count >= most || texts_.size() >= kMaxLabels) {
            return;
        }
        const bool contour = label.shape == model::MapShape::MainContour;
        if (!wanted(label.shape) || (!contour && named_.count(label.text))) {
            continue;
        }
        const auto* font = contour ? ui.fonts.map_small : ui.fonts.map;
        const double width = map_text_.get(font, label.text).width;
        for (const auto& place : model::places_along(label.line, width, kMapWidth, kMapHeight)) {
            if (reserve_along(place, width)) {
                texts_.push_back({static_cast<float>(place.middle.x), static_cast<float>(place.middle.y),
                                  static_cast<float>(place.angle), label.text, line_color(label.shape, ui.dark), contour});
                named_.insert(label.text);
                ++count;
                break;
            }
        }
    }
}

void MapPage::draw_track(const model::MapProjection& projection, UiContext& ui) {
    const auto& sketch = ui.gnss.track_sketch();
    const auto& points = sketch.points();
    if (points.empty()) {
        return;
    }
    const auto pixels = [&](const model::SketchPoint& p) {
        return projection.to_pixels({sketch.latitude(p), sketch.longitude(p)});
    };
    const auto draw_part = [&](bool recorded, float half, uint32_t color) {
        model::MapPoint last{};
        const auto line_to = [&](const model::MapPoint& p, bool wanted) {
            if (wanted) {
                raster_->stroke(static_cast<float>(last.x), static_cast<float>(last.y), static_cast<float>(p.x),
                                static_cast<float>(p.y), half);
                raster_->dot(static_cast<float>(p.x), static_cast<float>(p.y), half);
            }
            last = p;
        };
        for (size_t i = 0; i < points.size(); ++i) {
            const auto p = pixels(points[i]);
            const bool part_end = i + 1 == points.size() || points[i + 1].starts_segment ||
                                  points[i + 1].recorded != points[i].recorded;
            if (points[i].starts_segment) {
                last = p;
            }
            else if (part_end || std::hypot(p.x - last.x, p.y - last.y) >= 1.5) {
                line_to(p, points[i].recorded == recorded);
            }
        }
        if (sketch.joined()) {  // from the last kept point to the position
            line_to(pixels(sketch.position()), sketch.position().recorded == recorded);
        }
        raster_->paint(color);
    };
    draw_part(false, 1.4f, kTrackColor);
    draw_part(true, 2.4f, 0xffffff);
    draw_part(true, 1.4f, kRecordedColor);
}

void MapPage::draw_error_circle(const Scene& scene, const model::MapProjection& projection) {
    const double radius = scene.error_m / projection.metres_per_px();
    if (!scene.has_position || !(radius >= 8.0) || radius > 2000.0) {  // NaN, under the marker, or everywhere
        return;
    }
    const auto at = projection.to_pixels(scene.position);
    constexpr int kSteps = 48;
    const auto corner = [&](int i) {
        const double a = 2.0 * kPi * (i % kSteps) / kSteps;
        return std::pair{static_cast<float>(at.x + radius * std::cos(a)), static_cast<float>(at.y + radius * std::sin(a))};
    };
    for (int i = 0; i < kSteps; ++i) {
        const auto [ax, ay] = corner(i);
        const auto [bx, by] = corner(i + 1);
        raster_->edge(ax, ay, bx, by);
    }
    raster_->paint(kMarkerColor, 0.16f);
    for (int i = 0; i < kSteps; ++i) {
        const auto [ax, ay] = corner(i);
        const auto [bx, by] = corner(i + 1);
        raster_->stroke(ax, ay, bx, by, 0.6f);
    }
    raster_->paint(kMarkerColor, 0.8f);
}

void MapPage::draw_marker(const Scene& scene, const model::MapProjection& projection) {
    if (!scene.has_position) {
        return;
    }
    const auto at = projection.to_pixels(scene.position);
    if (at.x < -20.0 || at.y < -20.0 || at.x > kMapWidth + 20.0 || at.y > kMapHeight + 20.0) {
        return;
    }
    const auto x = static_cast<float>(at.x);
    const auto y = static_cast<float>(at.y);
    const uint32_t color = scene.has_fix ? kMarkerColor : kMarkerOldColor;
    const bool arrow = scene.has_fix && !std::isnan(scene.course);
    const auto s = static_cast<float>(arrow ? std::sin(scene.course * kPi / 180.0) : 0.0);
    const auto c = static_cast<float>(arrow ? std::cos(scene.course * kPi / 180.0) : 0.0);
    for (const float grow : {1.6f, 0.0f}) {
        if (arrow) {  // in its own pass: overlapping shapes may turn against each other
            const float tip = 13.0f + grow * 1.6f;
            const float side = 5.0f + grow;
            raster_->edge(x + s * tip, y - c * tip, x + c * side, y + s * side);
            raster_->edge(x + c * side, y + s * side, x - c * side, y - s * side);
            raster_->edge(x - c * side, y - s * side, x + s * tip, y - c * tip);
            raster_->paint(grow > 0.0f ? 0xffffff : color);
        }
        raster_->dot(x, y, 5.0f + grow);
        raster_->paint(grow > 0.0f ? 0xffffff : color);
    }
}

// Left edge, middle.
int MapPage::add_text(int x, int y, const std::string& text, UiContext& ui) {
    const int width = map_text_.get(ui.fonts.map, text).width;
    texts_.push_back({x + width / 2.0f, static_cast<float>(y), 0.0f, text, ink_color(ui.dark)});
    return width;
}

void MapPage::draw_scale(const model::MapProjection& projection, int bottom, UiContext& ui) {
    const double metres = model::scale_bar_metres(projection.metres_per_px(), 60);
    const auto length = static_cast<float>(metres / projection.metres_per_px());
    const float y = static_cast<float>(bottom) - 5.0f;
    for (const float half : {1.5f, 0.6f}) {
        raster_->stroke(5.0f - half, y, 5.0f + length + half, y, half);
        raster_->stroke(5.0f, y - 4.0f - half, 5.0f, y, half);
        raster_->stroke(5.0f + length, y - 4.0f - half, 5.0f + length, y, half);
        raster_->paint(half > 1.0f ? halo_color(ui.dark) : ink_color(ui.dark));
    }
    add_text(4, bottom - 15, scale_text(metres), ui);
}

void MapPage::draw(const Scene& scene, UiContext& ui) {
    if (!canvas_ || !raster_) {
        return;
    }
    const model::MapProjection projection(scene.centre, scene.zoom, kMapWidth, kMapHeight);
    const auto& palette = model::map_palette(ui.dark);
    texts_.clear();
    taken_.clear();
    symbols_.clear();
    named_.clear();
    if (renderer_) {
        renderer_->draw(*raster_, projection, scene.zoom, palette, scene.layers);
    }
    else {
        raster_->clear(palette.background);
    }

    // The fixed parts first, names go around them.
    const bool credits = scene.credits && !credits_.empty();
    const int scale_bottom = kMapHeight - (credits ? kCreditsHeight : 0);  // both do not fit side by side
    taken_.push_back({0, scale_bottom - 22, 72, scale_bottom});
    if (!scene.note.empty()) {
        const int width = add_text(3, 8, scene.note, ui);
        taken_.push_back({0, 0, 6 + width, 16});
    }
    if (credits) {
        const int width = map_text_.get(ui.fonts.small, credits_).width;
        taken_.push_back({kMapWidth - width - 4, kMapHeight - kCreditsHeight, kMapWidth, kMapHeight});
    }
    if (scene.has_position) {
        const auto at = projection.to_pixels(scene.position);
        const int x = static_cast<int>(std::clamp(at.x, -1000.0, 1000.0));
        const int y = static_cast<int>(std::clamp(at.y, -1000.0, 1000.0));
        taken_.push_back({x - 8, y - 8, x + 8, y + 8});
    }
    place_labels(ui);
    draw_error_circle(scene, projection);
    for (auto it = symbols_.rbegin(); it != symbols_.rend(); ++it) {
        model::draw_map_symbol(*raster_, (*it)->symbol, (*it)->x, (*it)->y, ui.dark);
    }
    draw_track(projection, ui);
    draw_marker(scene, projection);
    if (scene.moved) {
        const float x = kMapWidth / 2.0f;
        const float y = kMapHeight / 2.0f;
        for (const float half : {1.5f, 0.6f}) {
            raster_->stroke(x - 9.0f, y, x - 3.0f, y, half);
            raster_->stroke(x + 3.0f, y, x + 9.0f, y, half);
            raster_->stroke(x, y - 9.0f, x, y - 3.0f, half);
            raster_->stroke(x, y + 3.0f, x, y + 9.0f, half);
            raster_->paint(half > 1.0f ? halo_color(ui.dark) : ink_color(ui.dark));
        }
    }
    draw_scale(projection, scale_bottom, ui);

    for (const auto& t : texts_) {
        raster_->stamp(map_text_.get(t.small ? ui.fonts.map_small : ui.fonts.map, t.text), t.x, t.y, t.angle, t.color,
                       halo_color(ui.dark));
    }
    if (credits) {
        const auto& stamp = map_text_.get(ui.fonts.small, credits_);
        const float left = static_cast<float>(kMapWidth - stamp.width - 4);
        const float middle = kMapHeight - kCreditsHeight / 2.0f + 0.5f;
        raster_->stroke(left, middle, kMapWidth, middle, kCreditsHeight / 2.0f - 0.5f);
        raster_->paint(halo_color(ui.dark));
        raster_->stamp(stamp, left + 2.0f + stamp.width / 2.0f, middle, 0.0f, ink_color(ui.dark), halo_color(ui.dark));
    }
    lv_obj_invalidate(canvas_);
}

void MapPage::update(UiContext& ui) {
    if (!usable_) {
        return;
    }
    moved_ = ui.settings.map_moved;
    Scene scene = make_scene(ui);
    // Always shown after opening the page, later in the help: the screen is small.
    scene.credits = credits_due(opened_at_);
    choose_map(scene);
    if (differs(scene)) {
        const auto start = std::chrono::steady_clock::now();
        draw(scene, ui);
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        ++pictures_;
        draw_ms_ += ms;
        longest_ms_ = std::max(longest_ms_, ms);
        drawn_ = scene;
        drawn_once_ = true;
    }
}

void MapPage::open_menu(bool open, UiContext& ui) {
    if (menu_) {
        lv_obj_delete(menu_);
        menu_ = nullptr;
    }
    if (!open || !canvas_) {
        return;
    }
    const auto& c = ui.colors;
    constexpr int kRow = 16;
    constexpr int kMenuWidth = 158;
    menu_ = make_box(lv_obj_get_parent(canvas_), 0, 0, kMenuWidth, kMapHeight);
    lv_obj_set_style_bg_color(menu_, c.background, 0);
    lv_obj_set_style_bg_opa(menu_, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(menu_, 1, 0);
    lv_obj_set_style_border_color(menu_, c.grid, 0);
    lv_obj_set_style_border_side(menu_, LV_BORDER_SIDE_RIGHT, 0);
    for (int i = 0; i < model::kMapLayerCount; ++i) {
        const auto layer = static_cast<model::MapLayer>(i);
        const bool on = ui.settings.map_layers.shows(layer);
        const bool selected = i == menu_row_;
        auto* row = make_box(menu_, 2, 2 + i * kRow, kMenuWidth - 5, kRow);
        lv_obj_set_style_radius(row, 3, 0);
        lv_obj_set_style_bg_color(row, c.panel, 0);
        lv_obj_set_style_bg_opa(row, selected ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_color(row, c.accent, 0);
        lv_obj_set_style_border_width(row, selected ? 1 : 0, 0);
        auto* label = make_label(row, ui.fonts.body, selected ? c.text : c.label, model::MapLayers::title(layer));
        lv_obj_align(label, LV_ALIGN_LEFT_MID, 5, 0);
        auto* value = make_label(row, ui.fonts.body_bold, on ? c.accent : c.text_dim, on ? "On" : "Off");
        lv_obj_align(value, LV_ALIGN_RIGHT_MID, -5, 0);
    }
}

bool MapPage::on_menu_key(uint32_t key, UiContext& ui) {
    if (key == '6' || key == LV_KEY_DOWN) {
        menu_row_ = (menu_row_ + 1) % model::kMapLayerCount;
    }
    else if (key == LV_KEY_UP) {
        menu_row_ = (menu_row_ + model::kMapLayerCount - 1) % model::kMapLayerCount;
    }
    else if (key == '7' || key == LV_KEY_ENTER) {
        ui.settings.map_layers.toggle(static_cast<model::MapLayer>(menu_row_));
        ui.settings_changed();
        update(ui);
    }
    open_menu(true, ui);
    return true;
}

bool MapPage::on_key(uint32_t key, UiContext& ui) {
    if (!usable_) {
        return false;
    }
    if (menu_) {
        return on_menu_key(key, ui);
    }
    if (key == LV_KEY_ENTER) {
        open_menu(true, ui);
        return true;
    }
    auto& s = ui.settings;
    if (key == '6' || key == '7') {
        s.map_zoom = std::clamp(s.map_zoom + (key == '6' ? 1 : -1), kMinZoom, kMaxZoom);
        update(ui);
        return true;
    }
    const int dx = key == LV_KEY_LEFT ? -1 : key == LV_KEY_RIGHT ? 1 : 0;
    const int dy = key == LV_KEY_UP ? -1 : key == LV_KEY_DOWN ? 1 : 0;
    if (dx == 0 && dy == 0) {
        return false;
    }
    const auto centre = make_scene(ui).centre;
    const model::MapProjection projection(centre, s.map_zoom, kMapWidth, kMapHeight);
    const auto place = projection.to_place({kMapWidth / 2.0 + dx * kMapWidth / 4.0, kMapHeight / 2.0 + dy * kMapHeight / 3.0});
    s.map_moved = true;
    s.map_latitude = place.latitude;
    s.map_longitude = place.longitude;
    update(ui);
    return true;
}

bool MapPage::on_escape(UiContext& ui) {
    if (menu_) {
        open_menu(false, ui);
        return true;
    }
    if (!usable_ || !ui.settings.map_moved) {
        return false;
    }
    ui.settings.map_moved = false;
    update(ui);
    return true;
}

}  // namespace gnssui
