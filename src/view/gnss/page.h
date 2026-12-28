/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * One screen of GNSS Info. The main screen owns the status bar, key bar and
 * page switching; a page only fills the 320x132 content area.
 */

#pragma once

#include "gnss/ui_kit.h"

#include <cstdint>

namespace gnssui {

class Page {
public:
    virtual ~Page() = default;

    virtual const char* title() const = 0;
    virtual void build(lv_obj_t* parent, UiContext& ui) = 0;
    virtual void update(UiContext& ui) = 0;

    // Pages built from GSV data show a notice instead when the receiver sends none.
    virtual bool needs_satellite_data() const { return false; }

    // False: usable without data, so the "no data" notice does not cover it.
    virtual bool needs_data() const { return true; }

    // Labels for the page-specific keys 6 and 7 (nullptr = unused).
    virtual const char* key6_label() const { return nullptr; }
    virtual const char* key7_label() const { return nullptr; }

    // What the page shows and what its keys do, for the help overlay (fn+H).
    // Lines separated by '\n'.
    virtual const char* help() const { return nullptr; }

    // True: left and right (also Z and C) go to on_key() instead of changing the page.
    virtual bool wants_left_right() const { return false; }

    // Esc. True: the page used it, e.g. to leave a mode; else it leads to the first page.
    virtual bool on_escape(UiContext& ui) {
        (void)ui;
        return false;
    }

    // Return true when the key was handled.
    virtual bool on_key(uint32_t key, UiContext& ui) {
        (void)key;
        (void)ui;
        return false;
    }
};

}  // namespace gnssui
