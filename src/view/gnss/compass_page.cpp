/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "gnss/compass_page.h"

#include "compass_viewmodel.h"
#include "gnss/canvas_draw.h"
#include "gnss_format.h"
#include "gnss_viewmodel.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <utility>

namespace gnssui {
namespace {

constexpr int kSize = kContentHeight;
constexpr int kCentre = kSize / 2;
constexpr int kRadius = 58;
constexpr int kPanelX = kSize + 8;
constexpr int kPanelWidth = kWidth - kPanelX - 4;
constexpr int kRowsTop = 36;
constexpr int kRowHeight = 15;
constexpr uint64_t kResultShownMs = 6000;
constexpr uint64_t kNeedsFixShownMs = 4000;
constexpr double kDegToRad = 3.14159265358979323846 / 180.0;

int whole_degrees(double degrees) {
    return std::isnan(degrees) ? -1 : static_cast<int>(std::lround(degrees)) % 360;
}

std::string degrees_text(double degrees) {
    return std::isnan(degrees) ? std::string(model::kUnknown) : std::to_string(whole_degrees(degrees)) + "°";
}

}  // namespace

CompassPage::~CompassPage() {
    if (timer_) {
        lv_timer_delete(timer_);
    }
    if (ui_) {
        ui_->compass.close();
    }
    if (canvas_) {
        lv_obj_remove_event_cb_with_user_data(canvas_, delete_cb, this);
        lv_obj_delete(canvas_);
    }
    if (buffer_) {
        lv_draw_buf_destroy(buffer_);
    }
}

void CompassPage::delete_cb(lv_event_t* event) {
    if (auto* self = static_cast<CompassPage*>(lv_event_get_user_data(event))) {
        self->canvas_ = nullptr;
    }
}

// The heading changes faster than the GNSS data the other pages follow.
void CompassPage::timer_cb(lv_timer_t* timer) {
    auto* self = static_cast<CompassPage*>(lv_timer_get_user_data(timer));
    self->update(*self->ui_);
}

void CompassPage::build(lv_obj_t* parent, UiContext& ui) {
    const auto& c = ui.colors;
    ui_ = &ui;
    buffer_ = lv_draw_buf_create(kSize, kSize, LV_COLOR_FORMAT_RGB565, 0);
    canvas_ = lv_canvas_create(parent);
    lv_obj_set_pos(canvas_, 0, 0);
    if (buffer_) {
        lv_canvas_set_draw_buf(canvas_, buffer_);
    }
    // The canvas may be deleted with its parent before this page.
    lv_obj_add_event_cb(canvas_, delete_cb, LV_EVENT_DELETE, this);
    make_vline(parent, ui, kSize + 2, 2, kContentHeight - 4);

    readout_ = make_box(parent, kPanelX, 0, kPanelWidth, kContentHeight);
    heading_ = make_label(readout_, ui.fonts.huge, c.text);
    lv_obj_set_pos(heading_, 0, -2);
    cardinal_ = make_label(readout_, ui.fonts.big, c.accent);
    lv_obj_set_pos(cardinal_, 84, 6);
    static constexpr const char* kLabels[kRows] = {"North", "Declination", "Field", "Tilt", "GNSS course"};
    for (size_t i = 0; i < kRows; ++i) {
        rows_[i] = make_info_row(readout_, ui, 0, kRowsTop + static_cast<int>(i) * kRowHeight, kPanelWidth, kLabels[i]);
    }
    message_ = make_label(readout_, ui.fonts.small, c.warn);
    lv_obj_set_pos(message_, 0, kContentHeight - 16);

    calibration_ = make_box(parent, kPanelX, 0, kPanelWidth, kContentHeight);
    lv_obj_set_pos(make_label(calibration_, ui.fonts.title, c.accent, "CALIBRATING"), 0, 4);
    lv_obj_set_pos(make_label(calibration_, ui.fonts.body, c.text,
                              "Turn the device slowly\nin all directions, every\nside down once. Keep it\naway from iron."),
                   0, 26);
    auto* track = make_box(calibration_, 0, 96, kPanelWidth, 8);
    lv_obj_set_style_bg_color(track, c.grid, 0);
    lv_obj_set_style_bg_opa(track, LV_OPA_COVER, 0);
    progress_bar_ = make_box(calibration_, 0, 96, 1, 8);
    lv_obj_set_style_bg_color(progress_bar_, c.good, 0);
    lv_obj_set_style_bg_opa(progress_bar_, LV_OPA_COVER, 0);
    progress_text_ = make_label(calibration_, ui.fonts.small, c.text_dim);
    lv_obj_set_pos(progress_text_, 0, 108);
    lv_obj_add_flag(calibration_, LV_OBJ_FLAG_HIDDEN);

    ui.compass.open();
    timer_ = lv_timer_create(timer_cb, kRefreshMs, this);
    update(ui);
}

void CompassPage::draw(UiContext& ui, double heading, double course, bool trusted) {
    if (!canvas_ || !buffer_) {
        return;
    }
    const auto& c = ui.colors;
    lv_canvas_fill_bg(canvas_, c.background, LV_OPA_COVER);
    lv_layer_t layer;
    lv_canvas_init_layer(canvas_, &layer);
    draw::circle(&layer, kCentre, kCentre, kRadius, c.grid, 2);

    // Fixed mark: the top edge of the device.
    for (int i = 0; i < 6; ++i) {
        draw::line(&layer, kCentre - 5 + i, i, kCentre + 5 - i, i, c.text, 1);
    }
    if (std::isnan(heading)) {
        draw::text(&layer, ui.fonts.body, c.text_dim, kCentre, kCentre, ui.compass.reading() ? "Hold it flatter" : "No reading");
        lv_canvas_finish_layer(canvas_, &layer);
        return;
    }

    const auto at = [heading](double bearing, double radius) {
        const double a = (bearing - heading) * kDegToRad;
        return std::pair<int, int>{kCentre + static_cast<int>(std::lround(std::sin(a) * radius)),
                                   kCentre - static_cast<int>(std::lround(std::cos(a) * radius))};
    };
    const lv_color_t ink = trusted ? c.text : c.text_dim;
    for (int bearing = 0; bearing < 360; bearing += 15) {
        const auto [x1, y1] = at(bearing, kRadius - 1);
        const auto [x2, y2] = at(bearing, bearing % 45 == 0 ? kRadius - 9 : kRadius - 5);
        draw::line(&layer, x1, y1, x2, y2, bearing % 45 == 0 ? ink : c.text_dim, 1);
    }
    static constexpr const char* kLetters[] = {"N", "E", "S", "W"};
    for (int i = 0; i < 4; ++i) {
        const auto [x, y] = at(i * 90, kRadius - 18);
        draw::text(&layer, ui.fonts.body_bold, i == 0 ? c.bad : ink, x, y, kLetters[i]);
    }
    const auto [nx, ny] = at(0, kRadius - 27);
    const auto [sx, sy] = at(180, kRadius - 27);
    draw::line(&layer, kCentre, kCentre, nx, ny, trusted ? c.bad : c.text_dim, 3);
    draw::line(&layer, kCentre, kCentre, sx, sy, c.text_dim, 3);
    draw::dot(&layer, kCentre, kCentre, 3, ink, LV_OPA_COVER, 0);
    if (!std::isnan(course)) {
        const auto [x, y] = at(course, kRadius);
        draw::dot(&layer, x, y, 4, c.good, LV_OPA_COVER, 0);
    }
    lv_canvas_finish_layer(canvas_, &layer);
}

void CompassPage::show_calibration(UiContext& ui) {
    const double progress = ui.compass.calibration_progress();
    lv_obj_set_width(progress_bar_, std::max(1, static_cast<int>(std::lround(progress * kPanelWidth))));
    char text[40];
    std::snprintf(text, sizeof(text), "%.0f %%, ends by itself", progress * 100.0);
    set_text(progress_text_, text);
}

void CompassPage::update(UiContext& ui) {
    auto& compass = ui.compass;
    const auto& c = ui.colors;
    const uint64_t now = ui.gnss.now_ms();
    compass.poll(ui.gnss.state(), now);

    calibrating_ = compass.calibrating();
    if (calibrating_) {
        lv_obj_add_flag(readout_, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(calibration_, LV_OBJ_FLAG_HIDDEN);
        show_calibration(ui);
    }
    else {
        lv_obj_remove_flag(readout_, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(calibration_, LV_OBJ_FLAG_HIDDEN);
    }

    // Without a position yet, true north is unknown and the magnetic one is shown.
    const bool true_north = ui.settings.compass_true_north && compass.field_known();
    const double heading = true_north ? compass.true_heading_deg() : compass.magnetic_heading_deg();
    const bool disturbed = compass.disturbed();
    const bool trusted = compass.calibrated() && !disturbed;
    double course = ui.gnss.course_valid() ? ui.gnss.course_deg() : std::nan("");
    if (!true_north) {
        course = compass.field_known() ? std::fmod(course - compass.expected_field().declination_deg + 360.0, 360.0)
                                       : std::nan("");
    }
    const int heading_deg = whole_degrees(heading);
    const int course_deg = whole_degrees(course);
    const int trust = (trusted ? 1 : 0) + (compass.reading() ? 2 : 0);
    if (heading_deg != drawn_heading_ || course_deg != drawn_course_ || trust != drawn_trusted_) {
        draw(ui, heading, course, trusted);
        drawn_heading_ = heading_deg;
        drawn_course_ = course_deg;
        drawn_trusted_ = trust;
    }

    set_text(heading_, degrees_text(heading));
    set_text_color(heading_, trusted ? c.text : c.warn);
    set_text(cardinal_, std::isnan(heading) ? "" : model::cardinal_16(heading));
    set_text(rows_[0].value, true_north ? "true" : "magnetic");
    if (compass.field_known()) {
        const double declination = compass.expected_field().declination_deg;
        char text[24];
        std::snprintf(text, sizeof(text), "%.1f° %s", std::fabs(declination), declination < 0.0 ? "W" : "E");
        set_text(rows_[1].value, text);
        std::snprintf(text, sizeof(text), "%.0f/%.0f µT", compass.strength_ut(), compass.expected_field().strength_ut);
        set_text(rows_[2].value, compass.reading() ? std::string(text) : std::string(model::kUnknown));
    }
    else {
        set_text(rows_[1].value, "needs a fix");
        set_text(rows_[2].value, model::format_number(compass.strength_ut(), 0, " µT"));
    }
    set_text_color(rows_[2].value, disturbed ? c.warn : c.text);
    set_text(rows_[3].value, degrees_text(compass.tilt_deg()));
    set_text(rows_[4].value, degrees_text(course));

    using Result = viewmodel::CompassViewModel::CalibrationResult;
    const bool fresh = compass.last_result() != Result::None && now - compass.last_result_ms() < kResultShownMs;
    std::string message;
    bool good = false;
    if (compass.failed()) message = "Sensor cannot be read";
    else if (now < needs_fix_until_ms_ && !compass.field_known()) message = "True north needs a fix";
    else if (fresh && compass.last_result() == Result::Saved) { message = "Calibrated"; good = true; }
    else if (fresh && compass.last_result() == Result::NotSaved) message = "Calibrated, not saved";
    else if (fresh && compass.last_result() == Result::Disturbed) message = "Failed: iron nearby?";
    else if (fresh && compass.last_result() == Result::TimedOut) message = "Failed: turn it more";
    else if (!compass.calibrated()) message = "Not calibrated: press 7";
    else if (disturbed) message = "Disturbed: iron, magnet?";
    set_text(message_, message);
    set_text_color(message_, good ? c.good : c.warn);
}

bool CompassPage::on_key(uint32_t key, UiContext& ui) {
    if (key == '6' && !calibrating_) {
        if (ui.compass.field_known()) {
            ui.settings.compass_true_north = !ui.settings.compass_true_north;
        }
        else {
            // Only magnetic north is possible: say so instead of changing a choice nobody sees.
            needs_fix_until_ms_ = ui.gnss.now_ms() + kNeedsFixShownMs;
        }
    }
    else if (key == '7') {
        if (calibrating_) {
            ui.compass.cancel_calibration();
        }
        else {
            ui.compass.start_calibration(ui.gnss.now_ms());
        }
    }
    else {
        return false;
    }
    update(ui);
    return true;
}

}  // namespace gnssui
