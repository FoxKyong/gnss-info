/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * The single LVGL screen of GNSS Info: status bar, page content, key bar,
 * "no data" banner, key routing and page switching.
 *
 * Keys: Z/C or 4/5 previous/next page, 6/7 page actions, 8 theme,
 *       Esc back to the first page, hold Esc to exit, Fn+J screenshot.
 */

#pragma once

#include "gnss/bars.h"
#include "gnss/page.h"
#include "gnss_viewmodel.h"
#include "gnss/ui_kit.h"

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace view::widgets {
class Toast;
}

namespace gnssui {

class MainScreen {
public:
    MainScreen(app::AssetManager& assets, viewmodel::BaseViewModel& base,
               viewmodel::GnssViewModel& gnss, viewmodel::CompassViewModel& compass);
    ~MainScreen();

    MainScreen(const MainScreen&) = delete;
    MainScreen& operator=(const MainScreen&) = delete;

    void start();

    // Before start(): saved choices, where they are saved, and the page to open.
    ViewSettings& settings() { return ui_.settings; }
    void set_config_path(std::string path) { ui_.config_path = std::move(path); }
    void set_save_callback(std::function<void()> save) { ui_.save_settings = std::move(save); }
    bool set_initial_page(const std::string& name);  // lower-case title; false if unknown

    // Lower-case title of the page shown ("dashboard").
    std::string current_page_name() const;

private:
    using PageFactory = std::function<std::unique_ptr<Page>()>;

    void build();
    void teardown();
    void show_page(size_t index);
    void refresh();
    void refresh_key_bar();
    void refresh_banner();
    bool handle_key(uint32_t key, bool long_pressed);
    void handle_release(uint32_t key);
    void request_rebuild();
    void show_help(bool visible);

    static void revision_observer(lv_observer_t* observer, lv_subject_t* subject);
    static bool global_key_cb(uint32_t key, const char* name, bool long_pressed, void* user_data);
    static void key_release_cb(uint32_t key, const char* name, void* user_data);
    static void rebuild_async(void* user_data);

    UiContext ui_;
    std::vector<PageFactory> factories_;
    size_t page_index_{0};
    std::unique_ptr<Page> page_;

    lv_obj_t* screen_{nullptr};
    lv_obj_t* content_{nullptr};
    uint32_t shown_notice_{0};
    lv_obj_t* banner_{nullptr};
    lv_obj_t* banner_title_{nullptr};
    lv_obj_t* banner_detail_{nullptr};
    // The "no data" banner covers the page, so it has its own keys: 6, Enter and
    // Esc hide it until the state or the receiver changes, 7 opens Settings > Receiver.
    bool banner_keys_{false};
    bool banner_hidden_{false};
    viewmodel::DataState banner_state_{viewmodel::DataState::Receiving};
    std::string banner_source_;
    lv_obj_t* help_{nullptr};
    lv_obj_t* help_title_{nullptr};
    lv_obj_t* help_page_{nullptr};
    lv_obj_t* help_global_{nullptr};
    lv_obj_t* help_footer_{nullptr};
    bool help_visible_{false};
    std::unique_ptr<StatusBar> status_bar_;
    std::unique_ptr<KeyBar> key_bar_;
    std::unique_ptr<view::widgets::Toast> toast_;
    lv_observer_t* revision_observer_{nullptr};

    uint32_t esc_pressed_{0};
    bool exit_hint_shown_{false};
    bool rebuild_pending_{false};
};

}  // namespace gnssui
