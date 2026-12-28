/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "receiver_config.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <utility>

namespace platform {

bool is_supported_baud(int baud) {
    return std::find(kBaudRates.begin(), kBaudRates.end(), baud) != kBaudRates.end();
}

bool is_valid_receiver(const std::string& receiver) {
    return receiver == "cap" || receiver == "grove" || receiver == "usb" ||
           (receiver.size() > 1 && receiver.front() == '/');
}

GnssSourceConfig make_source_config(const std::string& receiver, int baud) {
    GnssSourceConfig config;  // the Cap: /dev/ttyS0, 115200, ext_5v_out
    config.baud = baud;
    if (receiver == "grove") {
        // The same UART as the Cap, on the Grove port; the port can also be I2C.
        config.kind = ReceiverKind::Grove;
        config.power_path = "/sys/class/leds/grove_5v_out/brightness";
        config.uart_select_path = "/sys/class/leds/grove_fun/brightness";
        config.other_power_path = "/sys/class/leds/ext_5v_out/brightness";
    }
    else if (receiver == "usb") {
        config.kind = ReceiverKind::Usb;
        config.device.clear();
        config.power_path.clear();
    }
    else if (receiver.size() > 1 && receiver.front() == '/') {
        config.kind = ReceiverKind::Path;
        config.device = receiver;
        config.power_path.clear();
    }
    else if (baud == 0) {
        config.baud = 115200;
    }
    return config;
}

std::vector<std::string> usb_serial_ports(const std::string& dev_dir) {
    // Sorted by driver, then by number, so ttyUSB2 comes before ttyUSB10.
    std::vector<std::pair<std::pair<int, int>, std::string>> found;
    std::error_code ec;
    for (std::filesystem::directory_iterator it(dev_dir, ec), end; !ec && it != end; it.increment(ec)) {
        const std::string name = it->path().filename().string();
        const int driver = name.rfind("ttyACM", 0) == 0 ? 0 : name.rfind("ttyUSB", 0) == 0 ? 1 : -1;
        const std::string number = name.size() > 6 ? name.substr(6) : "";
        if (driver < 0 || number.empty() || number.size() > 4 ||
            !std::all_of(number.begin(), number.end(), [](unsigned char c) { return std::isdigit(c); })) {
            continue;
        }
        found.push_back({{driver, std::stoi(number)}, it->path().string()});
    }
    std::sort(found.begin(), found.end());
    std::vector<std::string> ports;
    for (auto& entry : found) {
        ports.push_back(std::move(entry.second));
    }
    return ports;
}

}  // namespace platform
