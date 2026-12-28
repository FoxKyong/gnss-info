/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Turns the receiver chosen by the user (config "receiver" and "baud") into
 * the port, the baud rate and the board switches it needs.
 */

#pragma once

#include "gnss_source.h"

#include <array>
#include <string>
#include <vector>

namespace platform {

// Rates offered in the settings and accepted in the config file.
inline constexpr std::array<int, 9> kBaudRates = {4800, 9600, 19200, 38400, 57600, 115200, 230400, 460800, 921600};
bool is_supported_baud(int baud);

// "cap", "grove", "usb" or the absolute path of a serial port.
bool is_valid_receiver(const std::string& receiver);

// baud 0 = automatic: 115200 for the Cap (its receiver is known), otherwise
// found by listening. Unknown receivers fall back to the Cap.
GnssSourceConfig make_source_config(const std::string& receiver, int baud);

// USB serial ports under dev_dir, in the order they are tried: ttyACM* (u-blox
// and other receivers with their own USB), then ttyUSB* (USB-UART adapters).
std::vector<std::string> usb_serial_ports(const std::string& dev_dir = "/dev");

}  // namespace platform
