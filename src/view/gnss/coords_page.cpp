/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "gnss/coords_page.h"

#include "gnss_geo.h"
#include "gnss_viewmodel.h"

namespace gnssui {
namespace {

constexpr int kTop = 2;
constexpr int kRowHeight = 16;

std::string both(double lat, double lon, model::CoordinateFormat format) {
    if (std::isnan(lat) || std::isnan(lon)) {
        return model::kUnknown;
    }
    return model::format_latitude(lat, format) + "  " + model::format_longitude(lon, format);
}

}  // namespace

void CoordsPage::build(lv_obj_t* parent, UiContext& ui) {
    static constexpr const char* kLabels[kRows] = {"DEG", "DMS", "DDM", "UTM", "MGRS", "Locator", "Plus Code", "Geohash"};
    for (size_t i = 0; i < kRows; ++i) {
        rows_[i] = make_info_row(parent, ui, 4, kTop + static_cast<int>(i) * kRowHeight, kWidth - 8, kLabels[i]);
    }
    update(ui);
}

void CoordsPage::update(UiContext& ui) {
    const auto& s = ui.gnss.state();
    const auto& c = ui.colors;
    const bool fresh = ui.gnss.data_state() == viewmodel::DataState::Receiving && s.position_valid;
    const double lat = s.latitude;
    const double lon = s.longitude;

    set_text(rows_[0].value, both(lat, lon, model::CoordinateFormat::Decimal));
    set_text(rows_[1].value, both(lat, lon, model::CoordinateFormat::Dms));
    set_text(rows_[2].value, both(lat, lon, model::CoordinateFormat::Ddm));
    set_text(rows_[3].value, model::format_utm(model::to_utm(lat, lon)));
    set_text(rows_[4].value, model::format_mgrs(lat, lon, 5));
    set_text(rows_[5].value, model::maidenhead(lat, lon, 8));
    set_text(rows_[6].value, model::plus_code(lat, lon));
    set_text(rows_[7].value, model::geohash(lat, lon, 9));

    // Last known position stays visible, dimmed when stale, amber when estimated.
    const lv_color_t color = !fresh ? c.text_dim : (s.has_fix() ? c.text : c.warn);
    for (auto& row : rows_) {
        set_text_color(row.value, color);
    }
}

}  // namespace gnssui
