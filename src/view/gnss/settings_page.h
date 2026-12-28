/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Settings: key 6 selects the next row, key 7 changes its value. Every
 * change is saved at once to the user's config file.
 */

#pragma once

#include "gnss/page.h"

#include <array>

namespace gnssui {

class SettingsPage final : public Page {
public:
    const char* title() const override { return "SETTINGS"; }
    const char* help() const override {
        return "Every change is saved at once (path below).\n"
               "6, X or Down  next row;  F or Up  previous row\n"
               "7 or Enter  change the value\n"
               "Baud rate Auto finds the rate by listening.";
    }
    void build(lv_obj_t* parent, UiContext& ui) override;
    void update(UiContext& ui) override;
    const char* key6_label() const override { return "Down"; }
    const char* key7_label() const override { return "Change"; }
    bool needs_data() const override { return false; }
    bool on_key(uint32_t key, UiContext& ui) override;

    enum Row { Theme, StartPage, SpeedUnit, Coordinates, SkyPrn, Receiver, BaudRate, SatelliteOutput, TrackFiles, kRows };

private:
    struct RowWidgets {
        lv_obj_t* box{nullptr};
        lv_obj_t* label{nullptr};
        lv_obj_t* value{nullptr};
    };

    void change(int row, UiContext& ui);
    void mark_selection(UiContext& ui);

    lv_obj_t* list_{nullptr};  // scrolls: more rows than fit
    std::array<RowWidgets, kRows> rows_{};
    lv_obj_t* info_[2]{};
    int selected_{-1};
};

}  // namespace gnssui
