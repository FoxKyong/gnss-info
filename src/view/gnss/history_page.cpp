/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "gnss/history_page.h"

#include "gnss/canvas_draw.h"
#include "gnss_viewmodel.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <utility>

namespace gnssui {
namespace {

constexpr int kSpans[] = {120, 300, 900};  // seconds
constexpr const char* kSpanNames[] = {"2 min", "5 min", "15 min"};
constexpr int kLeft = 20;
constexpr int kRight = kWidth - 4;
constexpr int kTop = 20;  // header row and the top axis label above the plot
constexpr int kBottom = kContentHeight - 21;  // fix strip and time labels below
constexpr int kStripY = kBottom + 3;
constexpr int kStripH = 4;

int round_up(double value, int step) {
    return std::max(step, static_cast<int>(std::ceil(value / step)) * step);
}

}  // namespace

HistoryPage::~HistoryPage() {
    if (canvas_) {
        lv_obj_remove_event_cb_with_user_data(canvas_, delete_cb, this);
        lv_obj_delete(canvas_);
    }
    if (buffer_) {
        lv_draw_buf_destroy(buffer_);
    }
}

void HistoryPage::delete_cb(lv_event_t* event) {
    auto* self = static_cast<HistoryPage*>(lv_event_get_user_data(event));
    if (self) {
        self->canvas_ = nullptr;
    }
}

void HistoryPage::build(lv_obj_t* parent, UiContext& ui) {
    buffer_ = lv_draw_buf_create(kWidth, kContentHeight, LV_COLOR_FORMAT_RGB565, 0);
    canvas_ = lv_canvas_create(parent);
    lv_obj_set_pos(canvas_, 0, 0);
    if (buffer_) {
        lv_canvas_set_draw_buf(canvas_, buffer_);
    }
    lv_obj_add_event_cb(canvas_, delete_cb, LV_EVENT_DELETE, this);
    draw(ui);
}

void HistoryPage::update(UiContext& ui) {
    // Samples arrive at 1 Hz; redraw only when the history moved on.
    if (ui.gnss.history_samples_taken() != drawn_samples_) {
        draw(ui);
    }
}

void HistoryPage::draw(UiContext& ui) {
    if (!canvas_ || !buffer_) {
        return;
    }
    const auto& c = ui.colors;
    const auto& history = ui.gnss.history();
    drawn_samples_ = ui.gnss.history_samples_taken();
    const int span = kSpans[span_index_];
    const int plot_w = kRight - kLeft;
    const int plot_h = kBottom - kTop;

    lv_canvas_fill_bg(canvas_, c.background, LV_OPA_COVER);
    lv_layer_t layer;
    lv_canvas_init_layer(canvas_, &layer);

    // Visible samples: the last `span` seconds, newest at the right edge.
    const size_t count = std::min<size_t>(history.size(), static_cast<size_t>(span));
    const size_t first = history.size() - count;
    auto x_for = [&](size_t index) {  // index within history
        const double age = static_cast<double>(history.size() - 1 - index);
        return kRight - static_cast<int>(std::lround(age * plot_w / (span - 1)));
    };

    // Scale and header per metric.
    int y_max = 10;
    int y_step = 5;
    char header[96];
    const viewmodel::HistorySample* last = history.empty() ? nullptr : &history.back();
    switch (metric_) {
        case Metric::Satellites: {
            int peak = 0;
            for (size_t i = first; i < history.size(); ++i) peak = std::max<int>(peak, history[i].view);
            y_max = round_up(peak + 1, 5);
            y_step = y_max > 20 ? 10 : 5;
            header[0] = '\0';  // drawn below as a colour legend
            break;
            break;
        }
        case Metric::Cn0:
            y_max = 50;
            y_step = 10;
            std::snprintf(header, sizeof(header), "MEAN C/N0 of tracked  now %.0f dB-Hz", last ? last->mean_cn0 : 0.0f);
            break;
        case Metric::Hdop: {
            float peak = 0;
            for (size_t i = first; i < history.size(); ++i) peak = std::max(peak, history[i].hdop);
            y_max = round_up(std::min(peak, 50.0f), 5);
            y_step = y_max > 20 ? 10 : (y_max > 5 ? 5 : 1);
            if (last && last->hdop > 0) {
                std::snprintf(header, sizeof(header), "HDOP (fix only)  now %.1f", last->hdop);
            }
            else {
                std::snprintf(header, sizeof(header), "HDOP (fix only)  now --");
            }
            break;
        }
        case Metric::Count:
            header[0] = '\0';
            break;
    }
    if (metric_ == Metric::Satellites) {
        // Header doubles as the legend: each value in its line's colour.
        char used[24], tracked[24], view[24];
        std::snprintf(used, sizeof(used), "used %d", last ? last->used : 0);
        std::snprintf(tracked, sizeof(tracked), "tracked %d", last ? last->tracked : 0);
        std::snprintf(view, sizeof(view), "view %d", last ? last->view : 0);
        const std::pair<const char*, lv_color_t> parts[] = {
            {"SATS", c.label}, {used, c.good}, {tracked, c.text}, {view, c.text_dim}};
        int x = 2;
        for (const auto& [text, color] : parts) {
            draw::text(&layer, ui.fonts.small, color, x, 6, text, LV_TEXT_ALIGN_LEFT);
            lv_point_t size;
            lv_text_get_size(&size, text, ui.fonts.small, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
            x += size.x + 8;
        }
    }
    else {
        draw::text(&layer, ui.fonts.small, c.label, 2, 6, header, LV_TEXT_ALIGN_LEFT);
    }
    draw::text(&layer, ui.fonts.small, c.text_dim, kRight, 6, kSpanNames[span_index_], LV_TEXT_ALIGN_RIGHT);

    auto y_for = [&](double v) {
        v = std::clamp(v, 0.0, static_cast<double>(y_max));
        return kBottom - static_cast<int>(std::lround(v * plot_h / y_max));
    };

    // Grid and axis labels.
    for (int v = y_step; v <= y_max; v += y_step) {
        const int y = y_for(v);
        draw::line(&layer, kLeft, y, kRight, y, c.grid, 1, LV_OPA_COVER, 2);
        char label[8];
        std::snprintf(label, sizeof(label), "%d", v);
        draw::text(&layer, ui.fonts.small, c.text_dim, kLeft - 3, y, label, LV_TEXT_ALIGN_RIGHT);
    }
    draw::line(&layer, kLeft, kBottom, kRight, kBottom, c.label, 1);
    // Time ticks every quarter of the span.
    for (int q = 0; q <= 4; ++q) {
        const int x = kLeft + plot_w * q / 4;
        draw::line(&layer, x, kBottom, x, kBottom + 2, c.label, 1);
        char label[12];
        const int ago = span - span * q / 4;
        if (ago == 0) {
            std::snprintf(label, sizeof(label), "now");
        }
        else if (ago < 60) {
            std::snprintf(label, sizeof(label), "-%ds", ago);
        }
        else if (ago % 60 == 0) {
            std::snprintf(label, sizeof(label), "-%dm", ago / 60);
        }
        else {
            std::snprintf(label, sizeof(label), "-%dm%02d", ago / 60, ago % 60);
        }
        const lv_text_align_t align = q == 0 ? LV_TEXT_ALIGN_LEFT : (q == 4 ? LV_TEXT_ALIGN_RIGHT : LV_TEXT_ALIGN_CENTER);
        draw::text(&layer, ui.fonts.small, c.text_dim, q == 0 ? x - 2 : x, kContentHeight - 6, label, align);
    }

    if (count == 0) {
        draw::text(&layer, ui.fonts.body, c.text_dim, (kLeft + kRight) / 2, (kTop + kBottom) / 2, "collecting data");
        lv_canvas_finish_layer(canvas_, &layer);
        return;
    }

    // Fix strip: one run per fix state.
    auto fix_color = [&](uint8_t fix) {
        switch (fix) {
            case 3: return c.good;
            case 2: return c.warn;
            case 1: return c.warn;
            default: return c.bad;
        }
    };
    size_t run_start = first;
    for (size_t i = first + 1; i <= history.size(); ++i) {
        if (i == history.size() || history[i].fix != history[run_start].fix) {
            const int x1 = x_for(run_start);
            const int x2 = std::max(x1, x_for(i - 1));
            draw::rect(&layer, x1, kStripY, x2, kStripY + kStripH - 1, fix_color(history[run_start].fix),
                       history[run_start].fix == 1 ? LV_OPA_50 : LV_OPA_COVER);
            run_start = i;
        }
    }

    // One series as a polyline; `valid` gaps break the line.
    auto series = [&](auto value, auto valid, lv_color_t color, int width) {
        bool have = false;
        int px = 0, py = 0;
        for (size_t i = first; i < history.size(); ++i) {
            if (!valid(history[i])) {
                have = false;
                continue;
            }
            const int x = x_for(i);
            const int y = y_for(value(history[i]));
            if (have && (x != px || y != py)) {
                draw::line(&layer, px, py, x, y, color, width);
            }
            else if (!have) {
                draw::rect(&layer, x, y, x, y, color, LV_OPA_COVER);
            }
            have = true;
            px = x;
            py = y;
        }
    };

    switch (metric_) {
        case Metric::Satellites:
            series([](const viewmodel::HistorySample& h) { return static_cast<double>(h.view); },
                   [](const viewmodel::HistorySample&) { return true; }, c.text_dim, 1);
            series([](const viewmodel::HistorySample& h) { return static_cast<double>(h.tracked); },
                   [](const viewmodel::HistorySample&) { return true; }, c.text, 1);
            series([](const viewmodel::HistorySample& h) { return static_cast<double>(h.used); },
                   [](const viewmodel::HistorySample&) { return true; }, c.good, 2);
            break;
        case Metric::Cn0:
            series([](const viewmodel::HistorySample& h) { return static_cast<double>(h.mean_cn0); },
                   [](const viewmodel::HistorySample& h) { return h.tracked > 0; }, c.accent, 2);
            break;
        case Metric::Hdop:
            series([](const viewmodel::HistorySample& h) { return static_cast<double>(h.hdop); },
                   [](const viewmodel::HistorySample& h) { return h.fix >= 2 && h.hdop > 0; }, c.warn, 2);
            break;
        case Metric::Count:
            break;
    }

    lv_canvas_finish_layer(canvas_, &layer);
}

const char* HistoryPage::key6_label() const {
    switch (metric_) {
        case Metric::Satellites: return "Sats";
        case Metric::Cn0: return "C/N0";
        case Metric::Hdop: return "HDOP";
        case Metric::Count: break;
    }
    return "?";
}

const char* HistoryPage::key7_label() const {
    return kSpanNames[span_index_];
}

bool HistoryPage::on_key(uint32_t key, UiContext& ui) {
    if (key == '6') {
        metric_ = static_cast<Metric>((static_cast<int>(metric_) + 1) % static_cast<int>(Metric::Count));
    }
    else if (key == '7') {
        span_index_ = (span_index_ + 1) % 3;
    }
    else {
        return false;
    }
    draw(ui);
    return true;
}

}  // namespace gnssui
