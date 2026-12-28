/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Earth's magnetic field from the World Magnetic Model WMM2025: a compass
 * points to magnetic north, the course from GNSS is true, and the
 * declination is the difference. Strength and inclination tell whether a
 * magnetometer reading is plausible or disturbed.
 */

#pragma once

namespace model {

struct MagneticField {
    double declination_deg;  // magnetic north relative to true north, + east
    double inclination_deg;  // dip, + down
    double strength_ut;      // total field, microtesla
};

// WMM2025 covers 2025.0 to 2030.0; outside the date is clamped.
// Altitude above the ellipsoid in metres (any altitude on the ground will do).
MagneticField magnetic_field(double latitude, double longitude, double altitude_m, double decimal_year);

double decimal_year(int year, int month, int day);

}  // namespace model
