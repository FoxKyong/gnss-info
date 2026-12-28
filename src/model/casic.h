/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Commands for CASIC receivers (AT6558/AT6668, ATGM336H modules), from the
 * "CASIC Multimode Satellite Navigation Receiver Protocol Specification"
 * V4.2.0.3. Nothing here saves to the receiver's flash ($PCAS00 is never
 * built): settings sent this way last until the receiver loses power.
 */

#pragma once

#include <string>
#include <string_view>

namespace model {

// "$<body>*HH\r\n" with the NMEA XOR checksum of body.
std::string nmea_sentence(std::string_view body);

// $PCAS03 enabling GSA and GSV every fix and leaving every other sentence
// as configured (empty fields keep the current setting).
std::string casic_enable_satellite_sentences();

}  // namespace model
