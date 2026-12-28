/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "gnss/signal_page.h"

#include "gnss/canvas_draw.h"
#include "gnss_viewmodel.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

namespace gnssui {
namespace {

constexpr int kSnrMax = 55;
constexpr int kAxisWidth = 16;
constexpr int kChartLeft = kAxisWidth + 2;
constexpr int kChartRight = kWidth - 3;
constexpr int kChartTop = 15;
constexpr int kChartBottom = kContentHeight - 13;  // PRN labels below
constexpr int kMaxSlot = 26;

}  // namespace

SignalPage::~SignalPage() {
    if (canvas_) {
        lv_obj_remove_event_cb_with_user_data(canvas_, delete_cb, this);
        lv_obj_delete(canvas_);
    }
    if (buffer_) {
        lv_draw_buf_destroy(buffer_);
    }
}

void SignalPage::delete_cb(lv_event_t* event) {
    auto* self = static_cast<SignalPage*>(lv_event_get_user_data(event));
    if (self) {
        self->canvas_ = nullptr;
    }
}

void SignalPage::build(lv_obj_t* parent, UiContext& ui) {
    buffer_ = lv_draw_buf_create(kWidth, kContentHeight, LV_COLOR_FORMAT_RGB565, 0);
    canvas_ = lv_canvas_create(parent);
    lv_obj_set_pos(canvas_, 0, 0);
    if (buffer_) {
        lv_canvas_set_draw_buf(canvas_, buffer_);
    }
    lv_obj_add_event_cb(canvas_, delete_cb, LV_EVENT_DELETE, this);
    update(ui);
}

void SignalPage::update(UiContext& ui) {
    if (!canvas_ || !buffer_) {
        return;
    }
    const auto& s = ui.gnss.state();
    const auto& c = ui.colors;

    // Select and order satellites.
    std::vector<const model::Satellite*> sats;
    for (const auto& sat : s.satellites) {
        bool keep = true;
        switch (filter_) {
            case Filter::All: keep = true; break;
            case Filter::Used: keep = sat.used; break;
            case Filter::Gps: keep = sat.system == model::GnssSystem::Gps; break;
            case Filter::Glonass: keep = sat.system == model::GnssSystem::Glonass; break;
            case Filter::Galileo: keep = sat.system == model::GnssSystem::Galileo; break;
            case Filter::BeiDou: keep = sat.system == model::GnssSystem::BeiDou; break;
            case Filter::Qzss: keep = sat.system == model::GnssSystem::Qzss; break;
            case Filter::Sbas: keep = sat.system == model::GnssSystem::Sbas; break;
            case Filter::NavIC: keep = sat.system == model::GnssSystem::NavIC; break;
            case Filter::Count: break;
        }
        if (keep) {
            sats.push_back(&sat);
        }
    }
    if (sort_ == Sort::Snr) {
        std::stable_sort(sats.begin(), sats.end(),
                         [](auto* a, auto* b) { return a->best_snr() > b->best_snr(); });
    }
    else if (sort_ == Sort::Elevation) {
        std::stable_sort(sats.begin(), sats.end(),
                         [](auto* a, auto* b) { return a->elevation > b->elevation; });
    }

    lv_canvas_fill_bg(canvas_, c.background, LV_OPA_COVER);
    lv_layer_t layer;
    lv_canvas_init_layer(canvas_, &layer);

    const int chart_h = kChartBottom - kChartTop;
    auto y_for = [&](int snr) { return kChartBottom - chart_h * std::min(snr, kSnrMax) / kSnrMax; };

    // Grid every 10 dB-Hz with axis labels.
    for (int v = 10; v <= 50; v += 10) {
        const int y = y_for(v);
        draw::line(&layer, kChartLeft, y, kChartRight, y, c.grid, 1, LV_OPA_COVER, v == 30 ? 0 : 2);
        char label[4];
        std::snprintf(label, sizeof(label), "%d", v);
        draw::text(&layer, ui.fonts.small, c.text_dim, kAxisWidth, y, label, LV_TEXT_ALIGN_RIGHT);
    }
    draw::line(&layer, kChartLeft, kChartBottom, kChartRight, kChartBottom, c.label, 1);

    // Header: unit, filter, counts, mean SNR of used satellites.
    int used = 0, tracked = 0, sum_used = 0;
    for (auto* sat : sats) {
        const int snr = sat->best_snr();
        if (snr > 0) ++tracked;
        if (sat->used) {
            ++used;
            if (snr > 0) sum_used += snr;
        }
    }
    const int mean_used = (used > 0 && sum_used > 0) ? sum_used / used : 0;
    char header[112];
    char mean_text[16] = "";
    if (mean_used > 0) {
        std::snprintf(mean_text, sizeof(mean_text), "  avg %d", mean_used);
    }
    std::snprintf(header, sizeof(header), "C/N0 dB-Hz  %s  %d sats  tracked %d  used %d%s", key6_label(),
                  static_cast<int>(sats.size()), tracked, used, mean_text);
    draw::text(&layer, ui.fonts.small, c.label, 2, 6, header, LV_TEXT_ALIGN_LEFT);

    if (sats.empty()) {
        draw::text(&layer, ui.fonts.body, c.text_dim, (kChartLeft + kChartRight) / 2,
                   (kChartTop + kChartBottom) / 2, "No satellites in view");
        lv_canvas_finish_layer(canvas_, &layer);
        return;
    }

    if (mean_used > 0) {
        const int y = y_for(mean_used);
        draw::line(&layer, kChartLeft, y, kChartRight, y, c.accent, 1, LV_OPA_80, 3);
    }

    // Bars.
    const int width = kChartRight - kChartLeft;
    const int slot = std::min(kMaxSlot, width / static_cast<int>(sats.size()));
    const int bar_w = std::max(2, slot - (slot >= 8 ? 2 : 1));
    const int used_w = slot * static_cast<int>(sats.size());
    const int x0 = kChartLeft + (width - used_w) / 2;
    const bool show_values = slot >= 14;
    const bool show_prn = slot >= 12;

    for (size_t i = 0; i < sats.size(); ++i) {
        const auto* sat = sats[i];
        const int x = x0 + static_cast<int>(i) * slot + (slot - bar_w) / 2;
        const auto color = system_color(ui, sat->system);
        const int snr = sat->best_snr();
        if (snr > 0) {
            const int top = y_for(snr);
            if (sat->used) {
                draw::rect(&layer, x, top, x + bar_w - 1, kChartBottom - 1, color, LV_OPA_COVER);
            }
            else {
                draw::rect(&layer, x, top, x + bar_w - 1, kChartBottom - 1, color, LV_OPA_30, 1);
            }
            if (show_values) {
                char value[4];
                std::snprintf(value, sizeof(value), "%d", snr);
                // Background patch so the mean line does not run through the digits.
                lv_point_t size;
                lv_text_get_size(&size, value, ui.fonts.small, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
                const int cxv = x + bar_w / 2;
                draw::rect(&layer, cxv - size.x / 2 - 1, top - 11, cxv + size.x / 2 + 1, top - 2, c.background,
                           LV_OPA_COVER);
                draw::text(&layer, ui.fonts.small, sat->used ? c.text : c.text_dim, cxv, top - 6, value);
            }
        }
        else {
            // In view without signal: a short dim stub on the baseline.
            draw::rect(&layer, x, kChartBottom - 2, x + bar_w - 1, kChartBottom - 1, color, LV_OPA_50);
        }
        if (show_prn) {
            char prn[5];
            std::snprintf(prn, sizeof(prn), "%d", sat->prn);
            draw::text(&layer, ui.fonts.small, color, x + bar_w / 2, kChartBottom + 7, prn);
        }
        else {
            // Narrow bars: a colour strip under each bar identifies the system.
            draw::rect(&layer, x, kChartBottom + 3, x + bar_w - 1, kChartBottom + 5, color,
                       sat->used ? LV_OPA_COVER : LV_OPA_40);
        }
    }

    lv_canvas_finish_layer(canvas_, &layer);
}

const char* SignalPage::key6_label() const {
    switch (filter_) {
        case Filter::All: return "ALL";
        case Filter::Used: return "USED";
        case Filter::Gps: return "GPS";
        case Filter::Glonass: return "GLO";
        case Filter::Galileo: return "GAL";
        case Filter::BeiDou: return "BDS";
        case Filter::Qzss: return "QZSS";
        case Filter::Sbas: return "SBAS";
        case Filter::NavIC: return "NavIC";
        case Filter::Count: break;
    }
    return "?";
}

const char* SignalPage::key7_label() const {
    switch (sort_) {
        case Sort::System: return "By sys";
        case Sort::Snr: return "By SNR";
        case Sort::Elevation: return "By elev";
        case Sort::Count: break;
    }
    return "?";
}

bool SignalPage::on_key(uint32_t key, UiContext& ui) {
    if (key == '6') {
        filter_ = static_cast<Filter>((static_cast<int>(filter_) + 1) % static_cast<int>(Filter::Count));
    }
    else if (key == '7') {
        sort_ = static_cast<Sort>((static_cast<int>(sort_) + 1) % static_cast<int>(Sort::Count));
    }
    else {
        return false;
    }
    update(ui);
    return true;
}

}  // namespace gnssui
