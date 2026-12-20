/*
 * SPDX-License-Identifier: MIT
 */

#include "gnss/systems_page.h"

#include "gnss_viewmodel.h"

#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

namespace gnssui {
namespace {

constexpr int kHeaderY = 1;
constexpr int kFirstRowY = 15;
constexpr int kRowHeight = 14;
constexpr int kTotalY = kContentHeight - 15;

// Right edges of the numeric columns, left edge of the signal list.
constexpr int kNameX = 12;
constexpr int kViewRight = 94;
constexpr int kTrackedRight = 120;
constexpr int kUsedRight = 156;
constexpr int kMeanRight = 188;
constexpr int kMaxRight = 218;
constexpr int kSignalsX = 226;
constexpr int kNumberWidth = 30;

// The receiver's systems, listed also with nothing in view; others only when they appear.
constexpr std::array<model::GnssSystem, 6> kAlwaysShown = {
    model::GnssSystem::Gps, model::GnssSystem::Glonass, model::GnssSystem::Galileo, model::GnssSystem::BeiDou,
    model::GnssSystem::Qzss, model::GnssSystem::Sbas};
constexpr std::array<model::GnssSystem, 2> kShownWhenPresent = {model::GnssSystem::NavIC,
                                                                model::GnssSystem::Unknown};

lv_obj_t* number_label(lv_obj_t* parent, const lv_font_t* font, lv_color_t color, int right) {
    auto* label = make_label(parent, font, color, model::kUnknown);
    lv_obj_set_width(label, kNumberWidth);
    lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_x(label, right - kNumberWidth);
    return label;
}

struct SystemStats {
    int view{0};
    int tracked{0};
    int used{0};
    int snr_sum{0};
    int snr_count{0};
    int snr_max{0};
    std::vector<int> signals;  // signal ids seen with a C/N0
};

std::string int_text(int value) {
    return std::to_string(value);
}

}  // namespace

SystemsPage::Row SystemsPage::make_row(lv_obj_t* parent, const UiContext& ui, const lv_font_t* font) {
    const auto& c = ui.colors;
    Row row;
    row.dot = make_box(parent, 3, 0, 6, 6);
    lv_obj_set_style_radius(row.dot, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(row.dot, LV_OPA_COVER, 0);
    row.name = make_label(parent, font, c.text);
    lv_obj_set_x(row.name, kNameX);
    row.view = number_label(parent, font, c.text, kViewRight);
    row.tracked = number_label(parent, font, c.text, kTrackedRight);
    row.used = number_label(parent, font, c.text, kUsedRight);
    row.mean = number_label(parent, font, c.text, kMeanRight);
    row.max = number_label(parent, font, c.text, kMaxRight);
    row.signals = make_label(parent, ui.fonts.small, c.text_dim);
    lv_obj_set_x(row.signals, kSignalsX);
    lv_obj_set_width(row.signals, kWidth - kSignalsX - 2);
    lv_label_set_long_mode(row.signals, LV_LABEL_LONG_MODE_CLIP);
    return row;
}

void SystemsPage::place_row(Row& row, int y, bool visible) {
    for (auto* obj : {row.name, row.view, row.tracked, row.used, row.mean, row.max}) {
        lv_obj_set_y(obj, y);
        visible ? lv_obj_remove_flag(obj, LV_OBJ_FLAG_HIDDEN) : lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
    }
    if (row.signals) {
        lv_obj_set_y(row.signals, y + 2);
        visible ? lv_obj_remove_flag(row.signals, LV_OBJ_FLAG_HIDDEN)
                : lv_obj_add_flag(row.signals, LV_OBJ_FLAG_HIDDEN);
    }
    if (row.dot) {
        lv_obj_set_y(row.dot, y + 5);
        visible ? lv_obj_remove_flag(row.dot, LV_OBJ_FLAG_HIDDEN) : lv_obj_add_flag(row.dot, LV_OBJ_FLAG_HIDDEN);
    }
}

void SystemsPage::build(lv_obj_t* parent, UiContext& ui) {
    const auto& c = ui.colors;
    struct Header {
        const char* text;
        int x;
        bool right;
    };
    const Header headers[] = {{"SYSTEM", kNameX, false},  {"VIEW", kViewRight, true},
                              {"TRK", kTrackedRight, true}, {"USED", kUsedRight, true},
                              {"AVG", kMeanRight, true},    {"MAX", kMaxRight, true},
                              {"SIGNALS", kSignalsX, false}};
    for (const auto& h : headers) {
        auto* label = make_label(parent, ui.fonts.small, c.label, h.text);
        if (h.right) {
            lv_obj_set_width(label, kNumberWidth + 6);
            lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_RIGHT, 0);
            lv_obj_set_pos(label, h.x - kNumberWidth - 6, kHeaderY);
        }
        else {
            lv_obj_set_pos(label, h.x, kHeaderY);
        }
    }

    for (auto& row : rows_) {
        row = make_row(parent, ui, ui.fonts.body);
    }
    separator_ = make_box(parent, 2, kTotalY - 2, kWidth - 4, 1);
    lv_obj_set_style_bg_color(separator_, c.grid, 0);
    lv_obj_set_style_bg_opa(separator_, LV_OPA_COVER, 0);
    total_ = make_row(parent, ui, ui.fonts.body_bold);
    lv_obj_delete(total_.dot);
    total_.dot = nullptr;
    set_text(total_.name, "Total");
    set_text_color(total_.name, c.label);
    place_row(total_, kTotalY, true);
    update(ui);
}

void SystemsPage::update(UiContext& ui) {
    const auto& s = ui.gnss.state();
    const auto& c = ui.colors;

    std::array<SystemStats, model::kGnssSystemCount> stats{};
    SystemStats total;
    for (const auto& sat : s.satellites) {
        auto& st = stats[static_cast<size_t>(sat.system)];
        const int snr = sat.best_snr();
        for (auto* target : {&st, &total}) {
            ++target->view;
            if (snr > 0) ++target->tracked;
            if (sat.used) ++target->used;
            if (snr > 0 && (!used_only_ || sat.used)) {
                target->snr_sum += snr;
                ++target->snr_count;
                target->snr_max = std::max(target->snr_max, snr);
            }
        }
        for (size_t sig = 0; sig < model::kMaxSignals; ++sig) {
            if (sat.snr_by_signal[sig] > 0 &&
                std::find(st.signals.begin(), st.signals.end(), static_cast<int>(sig)) == st.signals.end()) {
                st.signals.push_back(static_cast<int>(sig));
            }
        }
    }

    std::vector<model::GnssSystem> shown(kAlwaysShown.begin(), kAlwaysShown.end());
    for (auto sys : kShownWhenPresent) {
        if (stats[static_cast<size_t>(sys)].view > 0 && shown.size() < kMaxRows) {
            shown.push_back(sys);
        }
    }

    auto fill = [&](Row& row, const SystemStats& st, lv_color_t name_color) {
        const bool any = st.view > 0;
        const lv_color_t value_color = any ? c.text : c.text_dim;
        set_text(row.view, int_text(st.view));
        set_text(row.tracked, int_text(st.tracked));
        set_text(row.used, int_text(st.used));
        set_text(row.mean, st.snr_count ? int_text(st.snr_sum / st.snr_count) : std::string(model::kUnknown));
        set_text(row.max, st.snr_count ? int_text(st.snr_max) : std::string(model::kUnknown));
        for (auto* obj : {row.view, row.tracked, row.mean, row.max}) {
            set_text_color(obj, value_color);
        }
        set_text_color(row.used, st.used ? c.good : value_color);
        set_text_color(row.name, any ? name_color : c.text_dim);
    };

    for (size_t i = 0; i < kMaxRows; ++i) {
        auto& row = rows_[i];
        const bool visible = i < shown.size();
        place_row(row, kFirstRowY + static_cast<int>(i) * kRowHeight, visible);
        if (!visible) {
            continue;
        }
        const auto sys = shown[i];
        const auto& st = stats[static_cast<size_t>(sys)];
        const auto color = system_color(ui, sys);
        set_text(row.name, model::system_name(sys));
        lv_obj_set_style_bg_color(row.dot, color, 0);
        lv_obj_set_style_bg_opa(row.dot, st.view ? LV_OPA_COVER : LV_OPA_30, 0);
        fill(row, st, color);

        std::string signals;
        auto ids = st.signals;
        std::sort(ids.begin(), ids.end());
        for (int id : ids) {
            const char* name = model::signal_name(sys, id);
            char fallback[8];
            if (!name) {
                std::snprintf(fallback, sizeof(fallback), "sig %d", id);
                name = fallback;
            }
            if (!signals.empty()) signals += ", ";
            signals += name;
        }
        set_text(row.signals, signals.empty() ? std::string(model::kUnknown) : signals);
    }

    fill(total_, total, c.label);
    // Totals: the signal column shows how many systems contribute to the fix.
    int systems_used = 0;
    int systems_seen = 0;
    for (const auto& st : stats) {
        systems_seen += st.view > 0;
        systems_used += st.used > 0;
    }
    char text[40];
    std::snprintf(text, sizeof(text), "%d of %d systems used", systems_used, systems_seen);
    set_text(total_.signals, text);
}

bool SystemsPage::on_key(uint32_t key, UiContext& ui) {
    if (key == '6') {
        used_only_ = !used_only_;
        update(ui);
        return true;
    }
    return false;
}

}  // namespace gnssui
