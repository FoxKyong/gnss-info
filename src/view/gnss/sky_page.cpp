/*
 * SPDX-License-Identifier: MIT
 */

#include "gnss/sky_page.h"

#include "gnss_viewmodel.h"

#include <cmath>
#include <cstdio>

namespace gnssui {
namespace {

constexpr int kSkySize = 132;
constexpr int kPanelX = kSkySize + 6;
constexpr int kRowHeight = 14;  // six rows (five systems + SBAS) end above the summary line

lv_obj_t* make_dot(lv_obj_t* parent, int x, int y, lv_color_t color, lv_opa_t fill, int border) {
    auto* dot = make_box(parent, x, y, 7, 7);
    lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(dot, color, 0);
    lv_obj_set_style_bg_opa(dot, fill, 0);
    lv_obj_set_style_border_color(dot, color, 0);
    lv_obj_set_style_border_width(dot, border, 0);
    return dot;
}

}  // namespace

void SkyPage::build(lv_obj_t* parent, UiContext& ui) {
    const auto& c = ui.colors;
    sky_ = std::make_unique<SkyPlot>(parent, 0, 0, kSkySize,
                                     SkyPlot::Options{ui.settings.sky_show_prn, true, 4});

    // Header of the summary table.
    auto* head = make_label(parent, ui.fonts.small, c.label, "SYSTEM");
    lv_obj_set_pos(head, kPanelX, 1);
    auto* head_counts = make_label(parent, ui.fonts.small, c.label, "USED/VIEW");
    lv_obj_set_width(head_counts, 70);
    lv_obj_set_style_text_align(head_counts, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_pos(head_counts, kPanelX + 52, 1);
    auto* head_snr = make_label(parent, ui.fonts.small, c.label, "SNR");
    lv_obj_set_width(head_snr, 50);
    lv_obj_set_style_text_align(head_snr, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_pos(head_snr, kWidth - 54, 1);

    constexpr std::array<model::GnssSystem, 6> kSystems = {
        model::GnssSystem::Gps,    model::GnssSystem::Glonass, model::GnssSystem::Galileo,
        model::GnssSystem::BeiDou, model::GnssSystem::Qzss,    model::GnssSystem::Sbas};
    for (size_t i = 0; i < kSystems.size(); ++i) {
        auto& row = rows_[i];
        row.system = kSystems[i];
        const int y = 15 + static_cast<int>(i) * kRowHeight;
        row.row = make_box(parent, kPanelX, y, kWidth - kPanelX - 4, kRowHeight);
        const auto color = system_color(ui, row.system);
        make_dot(row.row, 0, 4, color, LV_OPA_COVER, 0);
        auto* name = make_label(row.row, ui.fonts.body, color, model::system_name(row.system));
        lv_obj_set_pos(name, 11, 0);
        row.counts = make_label(row.row, ui.fonts.body, c.text, "");
        lv_obj_set_width(row.counts, 70);
        lv_obj_set_style_text_align(row.counts, LV_TEXT_ALIGN_RIGHT, 0);
        lv_obj_set_pos(row.counts, 52, 0);
        row.snr = make_label(row.row, ui.fonts.body, c.text, "");
        lv_obj_set_width(row.snr, 50);
        lv_obj_set_style_text_align(row.snr, LV_TEXT_ALIGN_RIGHT, 0);
        lv_obj_set_pos(row.snr, kWidth - kPanelX - 54, 0);
    }

    // Legend for the dot styles.
    const int legend_y = kContentHeight - 14;
    const auto legend_color = c.text_dim;
    // Legend dots in the text colour: solid / faint fill with ring / ring only.
    make_dot(parent, kPanelX, legend_y + 4, c.text, LV_OPA_COVER, 0);
    auto* l1 = make_label(parent, ui.fonts.small, legend_color, "used");
    lv_obj_set_pos(l1, kPanelX + 10, legend_y);
    make_dot(parent, kPanelX + 44, legend_y + 4, c.text, LV_OPA_20, 1);
    auto* l2 = make_label(parent, ui.fonts.small, legend_color, "tracked");
    lv_obj_set_pos(l2, kPanelX + 54, legend_y);
    make_dot(parent, kPanelX + 102, legend_y + 4, c.text_dim, LV_OPA_TRANSP, 1);
    auto* l3 = make_label(parent, ui.fonts.small, legend_color, "no signal");
    lv_obj_set_pos(l3, kPanelX + 112, legend_y);

    footer_ = make_label(parent, ui.fonts.small, c.text, "");
    lv_obj_set_pos(footer_, kPanelX, legend_y - 15);
    update(ui);
}

void SkyPage::update(UiContext& ui) {
    const auto& s = ui.gnss.state();
    const auto& c = ui.colors;
    int shown = 0;
    for (auto& row : rows_) {
        const int view = s.satellites_in_view(row.system);
        // The receiver's systems (GPS..QZSS) always listed; SBAS only when present.
        const bool always = row.system == model::GnssSystem::Gps ||
                            row.system == model::GnssSystem::Glonass ||
                            row.system == model::GnssSystem::Galileo ||
                            row.system == model::GnssSystem::BeiDou ||
                            row.system == model::GnssSystem::Qzss;
        if (!always && view == 0) {
            lv_obj_add_flag(row.row, LV_OBJ_FLAG_HIDDEN);
            continue;
        }
        lv_obj_remove_flag(row.row, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_y(row.row, 15 + shown * kRowHeight);
        ++shown;
        char text[24];
        std::snprintf(text, sizeof(text), "%d/%d", s.satellites_used(row.system), view);
        set_text(row.counts, text);
        set_text_color(row.counts, view ? c.text : c.text_dim);
        const double snr = s.mean_snr(row.system, false);
        set_text(row.snr, std::isnan(snr) ? std::string(model::kUnknown)
                                          : model::format_number(snr, 0, " dB"));
        set_text_color(row.snr, std::isnan(snr) ? c.text_dim : c.text);
    }

    // Totals: in view / tracked / used.
    int tracked = 0;
    for (const auto& sat : s.satellites) {
        if (sat.best_snr() > 0) {
            ++tracked;
        }
    }
    char footer[64];
    std::snprintf(footer, sizeof(footer), "view %d  tracked %d  used %d", s.satellites_in_view(),
                  tracked, s.satellites_used());
    set_text(footer_, footer);

    if (sky_) {
        sky_->update(ui, s);
    }
}

bool SkyPage::on_key(uint32_t key, UiContext& ui) {
    if (key != '6') {
        return false;
    }
    ui.settings.sky_show_prn = !ui.settings.sky_show_prn;
    if (sky_) {
        auto options = sky_->options();
        options.show_prn = ui.settings.sky_show_prn;
        sky_->set_options(options);
    }
    ui.settings_changed();
    update(ui);
    return true;
}

}  // namespace gnssui
