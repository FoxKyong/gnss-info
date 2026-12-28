/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 * SPDX-FileCopyrightText: 2026 Radim Vančo
 *
 * SPDX-License-Identifier: GPL-3.0-or-later AND MIT
 */

#include "app.h"

#include "application_config.h"
#include "asset_manager.h"
#include "base_viewmodel.h"
#include "compass_viewmodel.h"
#include "gnss/main_screen.h"
#include "gnss_viewmodel.h"
#include "logger.h"
#include "linux_input.h"
#include "receiver_config.h"
#include "theme.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <csignal>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#if USE_DESKTOP
#include "desktop_simulator_frame.h"
#endif

#if !USE_DESKTOP
#if APP_USE_DRM
#include "src/drivers/display/drm/lv_linux_drm.h"
#else
#include "src/drivers/display/fb/lv_linux_fbdev.h"
#endif
#endif

#ifndef APP_FRAMEBUFFER_DEVICE
#define APP_FRAMEBUFFER_DEVICE "/dev/fb0"
#endif

#ifndef APP_DRM_DEVICE
#define APP_DRM_DEVICE "/dev/dri/card0"
#endif

#ifndef APP_DRM_CONNECTOR_ID
#define APP_DRM_CONNECTOR_ID -1
#endif

#ifndef APP_CONFIG_FILE
#define APP_CONFIG_FILE "gnss-info.conf"
#endif

namespace app {
namespace {

void quit_requested_observer(lv_observer_t* observer, lv_subject_t* subject) {
    auto* running = static_cast<bool*>(lv_observer_get_user_data(observer));
    if (running && lv_subject_get_int(subject)) {
        *running = false;
    }
}

// User settings live in $XDG_CONFIG_HOME/gnss-info (or ~/.config/gnss-info) on both the
// device and the desktop; the packaged/default file is only read.
std::string writable_config_path() {
    if (const char* xdg_config_home = std::getenv("XDG_CONFIG_HOME")) {
        const std::filesystem::path root(xdg_config_home);
        if (!root.empty() && root.is_absolute()) {
            return (root / "gnss-info" / "gnss-info.conf").string();
        }
    }
    if (const char* home = std::getenv("HOME")) {
        const std::filesystem::path root(home);
        if (!root.empty() && root.is_absolute()) {
            return (root / ".config" / "gnss-info" / "gnss-info.conf").string();
        }
    }
    return APP_CONFIG_FILE;
}

struct SettingsPersistence {
    std::string path;
    ApplicationConfig config;

    void save(const char* reason) {
        std::string error;
        if (save_application_config(path, config, error)) {
            LOG_INFO("saved config: {} ({})", path, reason);
        } else {
            LOG_WARN("failed to save config {}: {}", path, error);
        }
    }
};

void persist_dark_mode_observer(lv_observer_t* observer, lv_subject_t* subject) {
    auto* persistence = static_cast<SettingsPersistence*>(lv_observer_get_user_data(observer));
    const bool dark_mode = lv_subject_get_int(subject) != 0;
    if (!persistence || dark_mode == persistence->config.dark_mode) {
        return;
    }
    persistence->config.dark_mode = dark_mode;
    persistence->save(dark_mode ? "dark_mode=yes" : "dark_mode=no");
}

void copy_view_settings(const gnssui::ViewSettings& from, ApplicationConfig& to) {
    to.speed_unit = from.speed_unit;
    to.coordinates = static_cast<int>(from.coordinate_format);
    to.sky_prn = from.sky_show_prn;
    to.start_page = from.start_page;
    to.auto_satellite_output = from.auto_satellite_output;
    to.record_nmea = from.record_nmea;
    to.map_hidden = from.map_layers.hidden_text();
    to.receiver = from.receiver;
    to.baud = from.baud;
}

// APPLaunch stops apps with SIGTERM (long Esc); exit the loop so destructors run
// and the GNSS power rail is restored.
std::atomic<bool> terminate_requested{false};

void handle_terminate(int) {
    terminate_requested = true;
}

// The receiver from the config, unless the environment names another source;
// fixed is then set and the Settings page cannot change it.
platform::GnssSourceConfig gnss_source_config(const ApplicationConfig& app_config, bool& fixed) {
    auto config = platform::make_source_config(app_config.receiver, app_config.baud);
    config.first_baud = app_config.last_baud;
    fixed = false;
    if (const char* device = std::getenv("GNSS_INFO_DEVICE")) {
        // As before the receiver setting: the given port with the Cap's power switch.
        config = platform::GnssSourceConfig{};
        config.device = device;
        fixed = true;
    }
    if (const char* baud = std::getenv("GNSS_INFO_BAUD")) {
        const int value = std::atoi(baud);
        if (std::string(baud) == "auto") {
            config.baud = 0;
        }
        else if (platform::is_supported_baud(value)) {
            config.baud = value;
        }
        else {
            LOG_WARN("GNSS_INFO_BAUD={} is not a supported rate; using {}", baud, config.baud);
        }
        fixed = true;
    }
    if (const char* power = std::getenv("GNSS_INFO_POWER_PATH")) {
        config.power_path = power;  // for tests: any file holding 0 or 1; empty disables
    }
    if (const char* replay = std::getenv("GNSS_INFO_REPLAY")) {
        config.replay_file = replay;
    }
#if USE_DESKTOP
    // Desktop default: replay the sample, unless a device (e.g. a pty) is given.
    // An empty GNSS_INFO_REPLAY uses the receiver from the settings, as on the device.
    else if (!std::getenv("GNSS_INFO_DEVICE")) {
        config.replay_file = GNSS_INFO_SAMPLE_FILE;
    }
#endif
    fixed = fixed || !config.replay_file.empty();
    return config;
}

#if !USE_DESKTOP
lv_display_t* init_device_display() {
#if APP_USE_DRM
    auto* display = lv_linux_drm_create();
    if (!display) {
        return nullptr;
    }

    if (lv_linux_drm_set_file(display, APP_DRM_DEVICE, APP_DRM_CONNECTOR_ID) != LV_RESULT_OK) {
        lv_display_delete(display);
        return nullptr;
    }

    platform::init_key_input(display);
    return display;
#else
    auto* display = lv_linux_fbdev_create();
    if (!display) {
        return nullptr;
    }

    // CardputerZero udev creates /dev/fb_lcd for the built-in panel; fbN numbering can
    // shift when HDMI is attached, so prefer the stable name when it exists.
    std::error_code fb_error;
    const char* fb_device = std::filesystem::exists("/dev/fb_lcd", fb_error) ? "/dev/fb_lcd"
                                                                              : APP_FRAMEBUFFER_DEVICE;
    LOG_INFO("framebuffer: {}", fb_device);
    if (lv_linux_fbdev_set_file(display, fb_device) != LV_RESULT_OK) {
        lv_display_delete(display);
        return nullptr;
    }

    platform::init_key_input(display);
    return display;
#endif
}
#endif

} // namespace

int Application::run() {
    // stdout goes to a pipe (journal) under APPLaunch: flush every line, not at exit.
    std::setvbuf(stdout, nullptr, _IOLBF, 0);
    logger::Logger::init();
    logger::Logger::set_tag("gnss-info");

    lv_init();

    AssetManager assets;
    for (const auto& root : assets.roots()) {
        LOG_INFO("asset root: {}", root.string());
    }

    viewmodel::BaseViewModel view_model;
    const std::string user_config_path = writable_config_path();
    // Defaults, then the packaged file, then the user's own choices on top.
    ApplicationConfig config;
    std::string config_error;
    std::vector<std::string> loaded;
    for (const std::string path : {std::string(APP_CONFIG_FILE), user_config_path}) {
        std::error_code filesystem_error;
        if (!loaded.empty() && path == loaded.back()) {
            continue;
        }
        if (!std::filesystem::is_regular_file(path, filesystem_error)) {
            continue;
        }
        if (!load_application_config(path, config, config_error)) {
            LOG_WARN("config {}: {}; other values kept", path, config_error);
        }
        loaded.push_back(path);
    }
    view_model.set_dark_mode(config.dark_mode);
    std::string loaded_text = loaded.empty() ? "defaults only" : loaded.front();
    for (size_t i = 1; i < loaded.size(); ++i) {
        loaded_text += " + " + loaded[i];
    }
    LOG_INFO("loaded config: {} (dark_mode={}, start_page={}, last_page={})", loaded_text,
             config.dark_mode ? "yes" : "no", kStartPageNames[config.start_page], config.last_page);

#if USE_DESKTOP
    DesktopSimulatorFrame simulator_frame(assets);
    auto* display = simulator_frame.display();
#else
    auto* display = init_device_display();
#endif
    if (!display) {
        LOG_ERROR("failed to initialize display");
        return 1;
    }

    auto* standard_font = assets.load_standard_font(12, app::StandardFontWeight::Regular);
    view::apply_lvgl_theme(display,
                           view_model.is_dark_mode(),
                           standard_font ? standard_font : LV_FONT_DEFAULT);

#if USE_DESKTOP
    simulator_frame.bind_dark_mode(view_model.dark_mode_subject());
#endif

    std::signal(SIGTERM, handle_terminate);
    std::signal(SIGINT, handle_terminate);

    bool source_fixed = false;
    viewmodel::GnssViewModel gnss(gnss_source_config(config, source_fixed));
    gnss.set_auto_satellite_output(config.auto_satellite_output);
    gnss.set_record_nmea(config.record_nmea);
    LOG_INFO("GNSS source: {} (receiver={}, auto_satellite_output={}, record_nmea={})",
             gnss.source_status().description, source_fixed ? "set by environment or replay" : config.receiver,
             config.auto_satellite_output ? "yes" : "no", config.record_nmea ? "yes" : "no");
    gnss.start();
    const char* iio_root = std::getenv("GNSS_INFO_IIO_ROOT");  // for tests: a directory like the kernel's
    viewmodel::CompassViewModel compass(
        iio_root ? iio_root : platform::MotionSensor::kIioRoot,
        std::filesystem::path(user_config_path).replace_filename("compass-calibration.conf").string());
    gnssui::MainScreen main_screen(assets, view_model, gnss, compass);
    SettingsPersistence persistence{user_config_path, config};
    {
        auto& settings = main_screen.settings();
        settings.speed_unit = config.speed_unit;
        settings.coordinate_format = static_cast<model::CoordinateFormat>(config.coordinates);
        settings.sky_show_prn = config.sky_prn;
        settings.start_page = config.start_page;
        settings.auto_satellite_output = config.auto_satellite_output;
        settings.record_nmea = config.record_nmea;
        settings.map_layers = model::MapLayers::from_hidden_text(config.map_hidden);
        settings.receiver = config.receiver;
        settings.baud = config.baud;
        settings.receiver_path = config.receiver.front() == '/' ? config.receiver : "";
        settings.source_fixed = source_fixed;
        main_screen.set_config_path(user_config_path);
        main_screen.set_save_callback([&persistence, &main_screen] {
            copy_view_settings(main_screen.settings(), persistence.config);
            persistence.save("settings");
        });
        const std::string start = config.start_page == 1 ? "dashboard"
                                  : config.start_page == 2 ? config.last_page
                                                           : "overview";
        if (!start.empty() && !main_screen.set_initial_page(start)) {
            LOG_WARN("unknown start page '{}', showing overview", start);
        }
    }
    main_screen.start();

    auto* dark_mode_observer = lv_subject_add_observer(view_model.dark_mode_subject(),
                                                        persist_dark_mode_observer,
                                                        &persistence);

    bool running = true;
    auto* quit_observer = lv_subject_add_observer(view_model.quit_requested_subject(),
                                                  quit_requested_observer,
                                                  &running);

#if !USE_DESKTOP
    // Without a delay callback lv_delay_ms() busy-waits, which kept one core at
    // 100 % on the device (measured 2026-12-11). The fbdev driver sets only the
    // tick callback; SDL sets both on the desktop.
    lv_delay_set_cb([](uint32_t ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); });
#endif

    LOG_INFO("LVGL app started at {}x{}", lv_display_get_horizontal_resolution(display),
             lv_display_get_vertical_resolution(display));
    while (running && !terminate_requested
#if USE_DESKTOP
           && simulator_frame.process_events()
#endif
    ) {
        // Sleep until the next LVGL timer is due, at most 5 ms (as in the
        // template since CardputerZero/Template 0749ebe).
        uint32_t until_next = lv_timer_handler();
        if (until_next == LV_NO_TIMER_READY) {
            until_next = 5;
        }
        lv_delay_ms(std::clamp<uint32_t>(until_next, 1, 5));
        // Another receiver: start with its rate next time.
        if (!source_fixed && gnss.auto_baud() != persistence.config.last_baud) {
            persistence.config.last_baud = gnss.auto_baud();
            persistence.save("last_baud");
        }
    }

    if (quit_observer) {
        lv_observer_remove(quit_observer);
    }
    if (dark_mode_observer) {
        lv_observer_remove(dark_mode_observer);
    }

    // Remember the page for "start_page=last" (only written when it changed).
    const std::string last_page = main_screen.current_page_name();
    if (persistence.config.start_page == 2 && last_page != persistence.config.last_page) {
        persistence.config.last_page = last_page;
        persistence.save("last_page");
    }

    return 0;
}

} // namespace app
