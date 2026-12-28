/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Shared colours, fonts and small helpers for the GNSS Info screens.
 * Layout (320x170): status bar 18 px, content 132 px, key bar 20 px.
 */

#pragma once

#include <functional>
#include <string>

#include "gnss_format.h"
#include "gnss_state.h"
#include "map_layers.h"
#include "lvgl.h"

#include <array>
#include <string>

namespace app {
class AssetManager;
}
namespace viewmodel {
class BaseViewModel;
class GnssViewModel;
class CompassViewModel;
}  // namespace viewmodel

namespace gnssui {

constexpr int kWidth = 320;
constexpr int kHeight = 170;
constexpr int kStatusBarHeight = 18;
constexpr int kKeyBarHeight = 20;
constexpr int kContentTop = kStatusBarHeight;
constexpr int kContentHeight = kHeight - kStatusBarHeight - kKeyBarHeight;  // 132

// Physical keys 4..8 sit under these x centres (M5Stack guideline).
constexpr std::array<int, 5> kKeyCentres = {49, 105, 161, 217, 273};

struct Colors {
    lv_color_t background;
    lv_color_t panel;
    lv_color_t grid;
    lv_color_t text;
    lv_color_t text_dim;
    lv_color_t label;
    lv_color_t accent;
    lv_color_t good;
    lv_color_t warn;
    lv_color_t bad;
    lv_color_t badge_text;
    std::array<lv_color_t, model::kGnssSystemCount> systems;
};

Colors make_colors(bool dark);

struct Fonts {
    const lv_font_t* small{nullptr};      // 10 px
    const lv_font_t* body{nullptr};       // 12 px
    const lv_font_t* body_bold{nullptr};  // 12 px medium
    const lv_font_t* title{nullptr};      // 14 px medium
    const lv_font_t* big{nullptr};        // 20 px medium
    const lv_font_t* huge{nullptr};       // 30 px medium
    const lv_font_t* mono{nullptr};       // 10 px monospace
    const lv_font_t* map_small{nullptr};  // 9 px, elevations on contours
    const lv_font_t* map{nullptr};        // 11 px, names on the map in any European language
};

Fonts load_fonts(app::AssetManager& assets);

// User choices that survive page switches and theme rebuilds.
struct ViewSettings {
    model::CoordinateFormat coordinate_format{model::CoordinateFormat::Decimal};
    bool sky_show_prn{false};
    int speed_unit{0};  // 0 km/h, 1 m/s, 2 kn, 3 mph (dashboard)
    int start_page{0};  // 0 Overview, 1 Dashboard, 2 last used
    bool auto_satellite_output{true};
    bool record_nmea{false};  // NMEA file next to each GPX track
    std::string receiver{"cap"};  // "cap", "grove", "usb" or a serial port path
    int baud{0};                  // 0 = auto
    std::string receiver_path;    // path from the config file, offered in Settings (not saved)
    bool source_fixed{false};     // set by the environment or a replay (not saved)
    bool compass_true_north{true};  // Compass page (not saved)
    int track_zoom{0};    // Track page: 0 = whole way (not saved)
    model::MapLayers map_layers;  // Map page: what is shown
    int map_zoom{15};     // Map page: zoom level (not saved)
    bool map_moved{false};  // Map page: shows map_latitude/longitude instead of the position (not saved)
    double map_latitude{0.0}, map_longitude{0.0};
    int settings_row{0};  // selected row on the Settings page (not saved)
};

struct UiContext {
    app::AssetManager& assets;
    viewmodel::BaseViewModel& base;
    viewmodel::GnssViewModel& gnss;
    viewmodel::CompassViewModel& compass;
    Fonts fonts;
    Colors colors;
    bool dark{true};
    ViewSettings settings{};
    std::string config_path;              // shown on the Settings page
    std::function<void()> save_settings;  // persist settings (set by the app)
    std::function<void()> rebuild;        // rebuild the screen (theme change)

    void settings_changed() const {
        if (save_settings) {
            save_settings();
        }
    }
};

lv_color_t system_color(const UiContext& ui, model::GnssSystem system);

// Plain container without theme styling.
lv_obj_t* make_box(lv_obj_t* parent, int x, int y, int w, int h);
lv_obj_t* make_label(lv_obj_t* parent, const lv_font_t* font, lv_color_t color, const char* text = "");

// Avoid redundant invalidation: only touch the label when the text changes.
void set_text(lv_obj_t* label, const std::string& text);

// "Label ........ value" row: label left, value right-aligned in width.
struct InfoRow {
    lv_obj_t* label{nullptr};
    lv_obj_t* value{nullptr};
};
InfoRow make_info_row(lv_obj_t* parent, const UiContext& ui, int x, int y, int width, const char* label);

// Vertical 1 px separator line.
lv_obj_t* make_vline(lv_obj_t* parent, const UiContext& ui, int x, int y, int height);
lv_obj_t* make_hline(lv_obj_t* parent, const UiContext& ui, int x, int y, int width);

// 1234 m -> "1234 m", 12345 m -> "12.35 km" (NaN -> kUnknown).
std::string format_distance(double metres);
// "/home/pi/.config/x" -> "~/.config/x"
std::string shorten_home(const std::string& path);
void set_text_color(lv_obj_t* label, lv_color_t color);

}  // namespace gnssui
