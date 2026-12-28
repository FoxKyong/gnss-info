/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Offline map around the position with the way walked, from vector map files
 * (*.pmtiles) in ~/maps. North up. Keys 6 and 7 zoom, F/X/Z/C move the map,
 * Esc returns to the position, Enter opens the list of layers.
 */

#pragma once

#include "gnss/page.h"

#include "gnss/map_text.h"
#include "map_library.h"
#include "map_renderer.h"

#include <cstdint>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace gnssui {

class MapPage final : public Page {
public:
    ~MapPage() override;

    const char* title() const override { return "MAP"; }
    const char* help() const override { return help_.c_str(); }
    bool needs_data() const override { return false; }  // the map alone is useful, too
    void build(lv_obj_t* parent, UiContext& ui) override;
    void update(UiContext& ui) override;
    const char* key6_label() const override { return !usable_ ? nullptr : menu_ ? "Next" : "Zoom +"; }
    const char* key7_label() const override { return !usable_ ? nullptr : menu_ ? "On/Off" : "Zoom -"; }
    bool on_key(uint32_t key, UiContext& ui) override;
    bool wants_left_right() const override { return moved_ || menu_; }
    bool on_escape(UiContext& ui) override;

private:
    // What a picture shows; a new one is drawn only when this changes visibly.
    struct Scene {
        model::GeoPoint centre;
        int zoom{0};
        bool moved{false};
        bool has_position{false};
        bool has_fix{false};
        model::GeoPoint position;
        double course{0.0};  // NaN: not moving
        size_t track_points{0};
        bool track_joined{false}, recording{false};
        double error_m{0.0};  // NaN: unknown
        model::MapLayers layers;
        bool credits{false};
        std::string note;
    };
    struct Box {
        int x1, y1, x2, y2;
    };
    struct Text {
        float x, y;   // middle
        float angle;  // radians clockwise
        std::string text;
        uint32_t color;
        bool small{false};
    };

    static void delete_cb(lv_event_t* event);
    Scene make_scene(UiContext& ui) const;
    bool differs(const Scene& scene) const;
    void choose_map(Scene& scene);
    void draw(const Scene& scene, UiContext& ui);
    void place_labels(UiContext& ui);
    void place_label(const model::MapRenderer::Label& label, UiContext& ui);
    void place_line_labels(model::MapShape last, size_t most, UiContext& ui);
    bool is_free(const Box& box) const;
    bool reserve_along(const model::MapTextPlace& place, double width);
    int add_text(int x, int y, const std::string& text, UiContext& ui);  // returns the width
    void draw_track(const model::MapProjection& projection, UiContext& ui);
    void draw_error_circle(const Scene& scene, const model::MapProjection& projection);
    void draw_marker(const Scene& scene, const model::MapProjection& projection);
    void draw_scale(const model::MapProjection& projection, int bottom, UiContext& ui);
    void set_help();
    void open_menu(bool open, UiContext& ui);  // the list of layers
    bool on_menu_key(uint32_t key, UiContext& ui);
    static bool credits_due(uint32_t opened) { return lv_tick_elaps(opened) < kCreditsMs; }

    static constexpr uint32_t kCreditsMs = 8000;

    lv_obj_t* canvas_{nullptr};
    lv_draw_buf_t* buffer_{nullptr};
    std::unique_ptr<model::MapRaster> raster_;
    model::MapLibrary library_;
    std::unique_ptr<model::MapRenderer> renderer_;
    std::string opened_path_;  // also when opening it failed
    std::string open_error_;
    std::string credits_;
    std::string help_;
    std::vector<Text> texts_;
    std::vector<Box> taken_;  // places of the picture that no name may cover
    std::vector<const model::MapRenderer::Label*> symbols_;
    std::set<std::string> named_;  // each name once per picture
    MapText map_text_;
    lv_obj_t* menu_{nullptr};
    int menu_row_{0};
    Scene drawn_;
    bool drawn_once_{false};
    int pictures_{0};
    double draw_ms_{0.0}, longest_ms_{0.0};
    bool usable_{false};
    bool moved_{false};
    uint32_t opened_at_{0};
};

}  // namespace gnssui
