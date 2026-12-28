/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 * SPDX-FileCopyrightText: 2026 Radim Vančo
 *
 * SPDX-License-Identifier: GPL-3.0-or-later AND MIT
 */

#pragma once

#include <string>

namespace app {

// Choice values are indices into the name tables below; the INI file holds
// the names. Unknown keys and sections are kept untouched on save.
struct ApplicationConfig {
    // [application]
    bool dark_mode = false;
    int start_page = 0;      // kStartPageNames
    std::string last_page;   // page title, lower case ("dashboard")
    // [display]
    int speed_unit = 0;      // kSpeedUnitNames
    int coordinates = 0;     // kCoordinateNames
    bool sky_prn = false;
    // [gnss] receiver: "cap", "grove", "usb" or the path of a serial port.
    std::string receiver = "cap";
    // [gnss] baud: 0 = auto.
    int baud = 0;
    int last_baud = 0;       // found by "auto" last time, tried first; 0 = none
    // [gnss] auto_satellite_output: re-enable GSV/GSA on CASIC receivers when
    // another app left them off (sent without saving to the receiver).
    bool auto_satellite_output = true;
    // [gnss] record_nmea: save the received sentences next to each GPX track.
    bool record_nmea = false;
    // [map] hidden: layers switched off on the Map page, e.g. "contours,shops".
    std::string map_hidden;
};

inline constexpr const char* kStartPageNames[] = {"overview", "dashboard", "last"};
inline constexpr const char* kSpeedUnitNames[] = {"kmh", "ms", "kn", "mph"};
inline constexpr const char* kCoordinateNames[] = {"deg", "dms", "ddm"};

// Applies the keys present in path on top of config (layering: defaults,
// then the packaged file, then the user's file).
bool load_application_config(const std::string& path,
                             ApplicationConfig& config,
                             std::string& error);
// Writes every key of config into path, keeping comments and other keys.
bool save_application_config(const std::string& path,
                             const ApplicationConfig& config,
                             std::string& error);

} // namespace app
