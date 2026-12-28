/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Text formatting for GNSS values. Pure C++; "—" style placeholders for unknowns.
 */

#pragma once

#include <string>

namespace model {

enum class CoordinateFormat {
    Decimal,  // 50.087500°N
    Dms,      // 50°05'15.00"N
    Ddm,      // 50°05.2500'N
};

constexpr const char* kUnknown = "--";

std::string format_latitude(double degrees, CoordinateFormat format);
std::string format_longitude(double degrees, CoordinateFormat format);
const char* coordinate_format_name(CoordinateFormat format);

// 16-point compass name for a course in degrees ("N", "NNE", ...).
const char* cardinal_16(double degrees);

// Fixed decimals with unit, or kUnknown for NaN: format_number(212.4, 1, " m").
std::string format_number(double value, int decimals, const char* unit = "");

// "12:34:56" from h/m/s; seconds are truncated.
std::string format_hms(int hour, int minute, double second);

// "1h 02m", "3m 05s", "12s".
std::string format_duration_ms(unsigned long long ms);

// Maidenhead locator with 6 (JN89ho) or 8 (JN89ho12) characters.
std::string maidenhead(double latitude, double longitude, int characters = 6);

}  // namespace model
