/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "gnss/main_screen.h"

#include "asset_manager.h"
#include "base_viewmodel.h"
#include "compass_viewmodel.h"
#include "gnss/overview_page.h"
#include "gnss/compass_page.h"
#include "gnss/coords_page.h"
#include "gnss/dashboard_page.h"
#include "gnss/fix_page.h"
#include "gnss/history_page.h"
#include "gnss/map_page.h"
#include "gnss/nmea_page.h"
#include "gnss/settings_page.h"
#include "gnss/signal_page.h"
#include "gnss/sky_page.h"
#include "gnss/systems_page.h"
#include "gnss/time_page.h"
#include "gnss/track_page.h"
#include "gnss/trip_page.h"
#include "gnss_viewmodel.h"
#include "linux_input.h"
#include "logger.h"
#include "screenshot_service.h"
#include "theme.h"
#include "toast.h"

#ifndef APP_VERSION
#define APP_VERSION "?"
#endif

#include <cctype>
#include <cstdio>
#include <string>

namespace gnssui {

MainScreen::MainScreen(app::AssetManager& assets, viewmodel::BaseViewModel& base,
                       viewmodel::GnssViewModel& gnss, viewmodel::CompassViewModel& compass)
    : ui_{assets, base, gnss, compass, load_fonts(assets), make_colors(base.is_dark_mode()), base.is_dark_mode()} {
    factories_.push_back([] { return std::make_unique<OverviewPage>(); });
    factories_.push_back([] { return std::make_unique<DashboardPage>(); });
    factories_.push_back([] { return std::make_unique<SkyPage>(); });
    factories_.push_back([] { return std::make_unique<SignalPage>(); });
    factories_.push_back([] { return std::make_unique<SystemsPage>(); });
    factories_.push_back([] { return std::make_unique<FixPage>(); });
    factories_.push_back([] { return std::make_unique<CoordsPage>(); });
    factories_.push_back([] { return std::make_unique<TimePage>(); });
    factories_.push_back([] { return std::make_unique<TripPage>(); });
    factories_.push_back([] { return std::make_unique<TrackPage>(); });
    factories_.push_back([] { return std::make_unique<MapPage>(); });
    if (compass.available()) {
        factories_.push_back([] { return std::make_unique<CompassPage>(); });
    }
    factories_.push_back([] { return std::make_unique<HistoryPage>(); });
    factories_.push_back([] { return std::make_unique<NmeaPage>(); });
    factories_.push_back([] { return std::make_unique<SettingsPage>(); });
    ui_.rebuild = [this] { request_rebuild(); };
}

namespace {
std::string lower(std::string text) {
    for (auto& ch : text) {
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    return text;
}
}  // namespace

bool MainScreen::set_initial_page(const std::string& name) {
    for (size_t i = 0; i < factories_.size(); ++i) {
        if (lower(factories_[i]()->title()) == name) {
            page_index_ = i;
            return true;
        }
    }
    return false;
}

std::string MainScreen::current_page_name() const {
    return page_ ? lower(page_->title()) : std::string();
}

MainScreen::~MainScreen() {
    lv_async_call_cancel(rebuild_async, this);
    platform::clear_global_key_listener(global_key_cb, this);
    platform::clear_key_release_listener(key_release_cb, this);
    teardown();
}

void MainScreen::start() {
    build();
    platform::set_global_key_listener(global_key_cb, this);
    platform::set_key_release_listener(key_release_cb, this);
}

void MainScreen::build() {
    ui_.dark = ui_.base.is_dark_mode();
    ui_.colors = make_colors(ui_.dark);

    auto* old_screen = screen_;
    screen_ = lv_obj_create(nullptr);
    lv_obj_remove_style_all(screen_);
    lv_obj_set_size(screen_, kWidth, kHeight);
    lv_obj_set_style_bg_color(screen_, ui_.colors.background, 0);
    lv_obj_set_style_bg_opa(screen_, LV_OPA_COVER, 0);
    lv_obj_clear_flag(screen_, LV_OBJ_FLAG_SCROLLABLE);

    status_bar_ = std::make_unique<StatusBar>(screen_, ui_);
    content_ = make_box(screen_, 0, kContentTop, kWidth, kContentHeight);
    key_bar_ = std::make_unique<KeyBar>(screen_, ui_);

    // "No data" banner covers the content area when nothing arrives.
    banner_ = make_box(screen_, 10, kContentTop + 14, kWidth - 20, kContentHeight - 28);
    lv_obj_set_style_bg_color(banner_, ui_.colors.panel, 0);
    lv_obj_set_style_bg_opa(banner_, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(banner_, 1, 0);
    lv_obj_set_style_border_color(banner_, ui_.colors.warn, 0);
    lv_obj_set_style_radius(banner_, 6, 0);
    lv_obj_set_style_pad_all(banner_, 8, 0);
    banner_title_ = make_label(banner_, ui_.fonts.title, ui_.colors.warn, "");
    lv_obj_align(banner_title_, LV_ALIGN_TOP_MID, 0, 0);
    banner_detail_ = make_label(banner_, ui_.fonts.body, ui_.colors.text, "");
    lv_obj_set_width(banner_detail_, kWidth - 36);
    lv_label_set_long_mode(banner_detail_, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_align(banner_detail_, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(banner_detail_, LV_ALIGN_TOP_MID, 0, 22);
    lv_obj_add_flag(banner_, LV_OBJ_FLAG_HIDDEN);

    // Help overlay (fn+H) over the content area, above the banner.
    help_ = make_box(screen_, 0, kContentTop, kWidth, kContentHeight);
    lv_obj_set_style_bg_color(help_, ui_.colors.panel, 0);
    lv_obj_set_style_bg_opa(help_, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_hor(help_, 8, 0);
    lv_obj_set_style_pad_ver(help_, 4, 0);
    help_title_ = make_label(help_, ui_.fonts.title, ui_.colors.accent, "");
    lv_obj_set_pos(help_title_, 0, 0);
    help_page_ = make_label(help_, ui_.fonts.body, ui_.colors.text, "");
    lv_obj_set_width(help_page_, kWidth - 16);
    lv_label_set_long_mode(help_page_, LV_LABEL_LONG_WRAP);
    lv_obj_set_pos(help_page_, 0, 19);
    auto* version = make_label(help_, ui_.fonts.small, ui_.colors.text_dim, "v" APP_VERSION);
    lv_obj_align(version, LV_ALIGN_TOP_RIGHT, 0, 3);
    help_global_ = make_label(help_, ui_.fonts.small, ui_.colors.label,
                              "4 5  pages    8  theme    fn+J  screenshot    Esc  back, hold: exit");
    lv_obj_align(help_global_, LV_ALIGN_BOTTOM_LEFT, 0, -13);
    // DejaVu Sans Mono: the interface font (Noto CJK) has no "č".
    help_footer_ = make_label(help_, ui_.fonts.mono, ui_.colors.text_dim,
                              "GNSS Info  GPL-3.0+  (c) 2026 Radim Vančo");
    lv_obj_align(help_footer_, LV_ALIGN_BOTTOM_LEFT, 0, 0);
    lv_obj_add_flag(help_, LV_OBJ_FLAG_HIDDEN);

    lv_screen_load(screen_);
    if (old_screen) {
        lv_obj_delete(old_screen);
    }

    // Toast lives on the top layer; rebuild it so it follows the theme.
    toast_.reset();
    view::apply_lvgl_theme(lv_display_get_default(), ui_.dark, ui_.fonts.body);
    toast_ = std::make_unique<view::widgets::Toast>(lv_layer_top(), ui_.base, ui_.assets);
    toast_->build();

    show_page(page_index_);
    show_help(false);

    if (revision_observer_) {
        lv_observer_remove(revision_observer_);
    }
    revision_observer_ = lv_subject_add_observer(ui_.gnss.revision_subject(), revision_observer, this);
}

void MainScreen::teardown() {
    if (revision_observer_) {
        lv_observer_remove(revision_observer_);
        revision_observer_ = nullptr;
    }
    page_.reset();
    toast_.reset();
    status_bar_.reset();
    key_bar_.reset();
}

void MainScreen::show_page(size_t index) {
    page_index_ = index % factories_.size();
    page_.reset();
    lv_obj_clean(content_);
    page_ = factories_[page_index_]();
    page_->build(content_, ui_);
    status_bar_->set_page(page_->title(), static_cast<int>(page_index_), static_cast<int>(factories_.size()));
    refresh();
}

void MainScreen::refresh() {
    status_bar_->update(ui_);
    if (page_) {
        page_->update(ui_);
    }
    if (ui_.gnss.notice_serial() != shown_notice_ && toast_) {
        shown_notice_ = ui_.gnss.notice_serial();
        toast_->show(ui_.gnss.notice_text(),
                     ui_.gnss.notice_is_problem() ? view::widgets::ToastTone::Warning : view::widgets::ToastTone::Success,
                     3000);
    }
    refresh_banner();
    refresh_key_bar();  // page key labels may change over time (e.g. a reset prompt timing out)
}

void MainScreen::show_help(bool visible) {
    help_visible_ = visible && help_ != nullptr;
    if (!help_) {
        return;
    }
    if (help_visible_) {
        const char* text = page_ ? page_->help() : nullptr;
        set_text(help_title_, std::string("HELP  ") + (page_ ? page_->title() : ""));
        set_text(help_page_, text ? text : "");
        lv_obj_remove_flag(help_, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(help_);
    }
    else {
        lv_obj_add_flag(help_, LV_OBJ_FLAG_HIDDEN);
    }
    refresh_key_bar();
}

void MainScreen::refresh_key_bar() {
    if (help_visible_) {
        key_bar_->set_labels({"Close", nullptr, nullptr, nullptr, nullptr});  // any key closes
        return;
    }
    const bool multi = factories_.size() > 1;
    const char* key6 = banner_keys_ ? "Hide" : page_ ? page_->key6_label() : nullptr;
    const char* key7 = banner_keys_ ? "Settings" : page_ ? page_->key7_label() : nullptr;
    key_bar_->set_labels({multi ? "Prev" : nullptr, multi ? "Next" : nullptr, key6, key7,
                          ui_.dark ? "Light" : "Dark"});
}

void MainScreen::refresh_banner() {
    const auto state = ui_.gnss.data_state();
    banner_keys_ = false;
    const auto& shown_config = ui_.gnss.source_config();
    const std::string shown_source = std::string(platform::receiver_kind_name(shown_config.kind)) + shown_config.device;
    if (state != banner_state_ || shown_source != banner_source_) {
        banner_state_ = state;
        banner_source_ = shown_source;
        banner_hidden_ = false;
    }
    if (state == viewmodel::DataState::Receiving) {
        if (page_ && page_->needs_satellite_data() && ui_.gnss.satellite_sentences_missing()) {
            set_text(banner_title_, "NO SATELLITE DATA");
            std::string last;
            switch (ui_.gnss.satellite_output_state()) {
                case model::SatelliteOutputPolicy::State::Requested:
                    last = "Asking the receiver to send it...";
                    break;
                case model::SatelliteOutputPolicy::State::NoResponse:
                    last = "Receiver ignored the request.";
                    break;
                default:
                    last = ui_.gnss.auto_satellite_output() ? "Another app may have changed its output."
                                                            : "Auto enable is off (config).";
                    break;
            }
            if (ui_.gnss.meshtastic_radio_running()) {
                last = "MeshZero radio (meshtasticd) runs.";  // the likely cause, more useful than the request state
            }
            set_text(banner_detail_, "Receiver sends no GSV, only:\n" + ui_.gnss.recent_sentence_types() + "\n" +
                                         last + "\nPosition and fix still work.");
            lv_obj_remove_flag(banner_, LV_OBJ_FLAG_HIDDEN);
        }
        else if (!lv_obj_has_flag(banner_, LV_OBJ_FLAG_HIDDEN)) {
            lv_obj_add_flag(banner_, LV_OBJ_FLAG_HIDDEN);
        }
        return;
    }
    if (banner_hidden_ || (page_ && !page_->needs_data())) {
        lv_obj_add_flag(banner_, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    using platform::ReceiverKind;
    const auto& source = ui_.gnss.source_status();
    const auto kind = ui_.gnss.source_config().kind;
    std::string detail;
    if (state == viewmodel::DataState::PortError) {
        set_text(banner_title_, "CANNOT OPEN GNSS PORT");
        detail = source.error;
        if (source.port_busy) {
            set_text(banner_title_, "GNSS PORT IN USE");
            detail = "Another app uses " + source.device + " and does not\nshare it. Close that app; GNSS Info goes on\nas soon as the port is free.";
        }
        else switch (kind) {
            case ReceiverKind::Cap: detail += "\nIs the Cap LoRa-1262 attached?"; break;
            case ReceiverKind::Usb: detail += "\nReceiver plugged in? USB switch at the hub side?"; break;
            default: detail += "\nSettings > Receiver chooses another port."; break;
        }
    }
    else if (state == viewmodel::DataState::Unreadable) {
        set_text(banner_title_, "NO NMEA IN THE DATA");
        detail = source.device + " sends data, but no NMEA sentence\ncan be read at " + std::to_string(source.baud) + " baud.\n" +
                 (source.baud_searching ? "Trying the other rates..." : "Settings > Baud rate: try Auto.");
    }
    else {
        set_text(banner_title_, "NO GNSS DATA");
        char line[96];
        if (source.bytes == 0) {
            std::snprintf(line, sizeof(line), "%s\nport open, nothing received yet", source.description.c_str());
        }
        else {
            const double silent = static_cast<double>(ui_.gnss.now_ms() - source.last_rx_ms) / 1000.0;
            std::snprintf(line, sizeof(line), "%s\nsilent for %.0f s (%llu bytes so far)",
                          source.description.c_str(), silent, static_cast<unsigned long long>(source.bytes));
        }
        detail = line;
        if (ui_.gnss.meshtastic_radio_running()) {
            detail += "\nMeshZero radio (meshtasticd) uses the port.";
        }
        else if (kind == ReceiverKind::Cap) {
            detail += "\nCap LoRa-1262 attached? Another app using the port?";
        }
        else if (kind == ReceiverKind::Grove) {
            detail += "\nReceiver on the Grove port? TX and RX swapped?";
        }
        else {
            detail += "\nIs this port the GNSS receiver?";
        }
    }
    set_text(banner_detail_, detail);
    lv_obj_remove_flag(banner_, LV_OBJ_FLAG_HIDDEN);
    banner_keys_ = true;
}

void MainScreen::request_rebuild() {
    if (!rebuild_pending_) {
        rebuild_pending_ = lv_async_call(rebuild_async, this) == LV_RESULT_OK;
    }
}

void MainScreen::rebuild_async(void* user_data) {
    auto* self = static_cast<MainScreen*>(user_data);
    if (!self) {
        return;
    }
    self->rebuild_pending_ = false;
    self->page_.reset();
    self->build();
}

bool MainScreen::handle_key(uint32_t key, bool long_pressed) {
    if (key == platform::kKeyHelp) {
        if (!long_pressed) {
            show_help(!help_visible_);
        }
        return true;
    }
    if (help_visible_ && key != platform::kKeyPrintScreen && !(key == LV_KEY_ESC && long_pressed)) {
        if (!long_pressed) {
            show_help(false);
        }
        if (key == LV_KEY_ESC) {
            esc_pressed_ = key;  // a held Esc still exits
        }
        return true;
    }
    if (key == platform::kKeyPrintScreen) {
        if (!long_pressed) {
            const auto result = platform::screenshot::capture_active_screen();
            if (result.success) {
                LOG_INFO("screenshot saved: {}", result.path);
                toast_->show_highlighted("Saved ", result.path, "", view::widgets::ToastTone::Success, 4000, true);
            }
            else {
                toast_->show("Screenshot failed: " + result.error, view::widgets::ToastTone::Error, 3200);
            }
        }
        return true;
    }

    if (key == LV_KEY_ESC) {
        if (long_pressed) {
            if (esc_pressed_ == key) {
                toast_->hide();
                ui_.base.request_quit();
            }
            return true;
        }
        esc_pressed_ = key;  // a held Esc still exits
        if (banner_keys_) {
            banner_hidden_ = true;
            refresh();
        }
        else if (page_ && page_->on_escape(ui_)) {
            refresh_key_bar();
        }
        else if (page_index_ != 0) {
            show_page(0);
        }
        else {
            exit_hint_shown_ = true;
            toast_->show_persistent_highlighted("Hold ", "ESC", " to exit", view::widgets::ToastTone::Warning);
        }
        return true;
    }

    if (long_pressed) {
        return true;  // no long-press actions besides Esc
    }

    if (page_ && page_->wants_left_right() && !banner_keys_) {
        const bool left = key == 'z' || key == 'Z' || key == LV_KEY_LEFT;
        const bool right = key == 'c' || key == 'C' || key == LV_KEY_RIGHT;
        if ((left || right) && page_->on_key(left ? LV_KEY_LEFT : LV_KEY_RIGHT, ui_)) {
            refresh_key_bar();
            return true;
        }
    }

    const size_t count = factories_.size();
    switch (key) {
        case 'z':
        case 'Z':
        case LV_KEY_LEFT:
        case '4':
            if (count > 1) {
                show_page((page_index_ + count - 1) % count);
            }
            return true;
        case 'c':
        case 'C':
        case LV_KEY_RIGHT:
        case '5':
            if (count > 1) {
                show_page((page_index_ + 1) % count);
            }
            return true;
        case '8':
            ui_.base.toggle_dark_mode();
            request_rebuild();
            return true;
        default:
            break;
    }

    if (banner_keys_ && (key == '6' || key == LV_KEY_ENTER)) {
        banner_hidden_ = true;
        refresh();
        return true;
    }
    if (banner_keys_ && key == '7') {
        ui_.settings.settings_row = SettingsPage::Receiver;
        show_page(factories_.size() - 1);  // Settings is the last page
        return true;
    }

    if (key == 'f' || key == 'F') {
        key = LV_KEY_UP;
    }
    else if (key == 'x' || key == 'X') {
        key = LV_KEY_DOWN;
    }
    if (page_ && page_->on_key(key, ui_)) {
        refresh_key_bar();
        return true;
    }
    return false;
}

void MainScreen::handle_release(uint32_t key) {
    if (key == LV_KEY_ESC && esc_pressed_ == key) {
        esc_pressed_ = 0;
        if (exit_hint_shown_) {
            exit_hint_shown_ = false;
            toast_->hide();
        }
    }
}

void MainScreen::revision_observer(lv_observer_t* observer, lv_subject_t*) {
    auto* self = static_cast<MainScreen*>(lv_observer_get_user_data(observer));
    if (self && self->page_) {
        self->refresh();
    }
}

bool MainScreen::global_key_cb(uint32_t key, const char*, bool long_pressed, void* user_data) {
    auto* self = static_cast<MainScreen*>(user_data);
    return self && self->handle_key(key, long_pressed);
}

void MainScreen::key_release_cb(uint32_t key, const char*, void* user_data) {
    auto* self = static_cast<MainScreen*>(user_data);
    if (self) {
        self->handle_release(key);
    }
}

}  // namespace gnssui
