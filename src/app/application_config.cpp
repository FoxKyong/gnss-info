/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 * SPDX-FileCopyrightText: 2026 Radim Vančo
 *
 * SPDX-License-Identifier: GPL-3.0-or-later AND MIT
 */

#include "application_config.h"

#include "receiver_config.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <vector>

namespace app {
namespace {

std::string trim(std::string value) {
    const auto is_not_space = [](unsigned char character) {
        return !std::isspace(character);
    };

    value.erase(value.begin(), std::find_if(value.begin(), value.end(), is_not_space));
    value.erase(std::find_if(value.rbegin(), value.rend(), is_not_space).base(), value.end());
    return value;
}

std::string lowercase(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char character) {
        return static_cast<char>(std::tolower(character));
    });
    return value;
}

bool parse_bool(const std::string& value, bool& result) {
    const auto normalized = lowercase(trim(value));
    if (normalized == "yes" || normalized == "true" || normalized == "1") {
        result = true;
        return true;
    }
    if (normalized == "no" || normalized == "false" || normalized == "0") {
        result = false;
        return true;
    }
    return false;
}

bool is_key(const std::string& line, const std::string& expected) {
    const auto separator = line.find('=');
    return separator != std::string::npos &&
           lowercase(trim(line.substr(0, separator))) == expected;
}

template <size_t N>
bool parse_choice(const std::string& value, const char* const (&names)[N], int& result) {
    const auto normalized = lowercase(trim(value));
    for (size_t i = 0; i < N; ++i) {
        if (normalized == names[i]) {
            result = static_cast<int>(i);
            return true;
        }
    }
    return false;
}

template <size_t N>
const char* choice_name(const char* const (&names)[N], int index) {
    return names[(index >= 0 && static_cast<size_t>(index) < N) ? index : 0];
}

// The keywords in any case; a path is kept as written.
bool parse_receiver(const std::string& value, std::string& result) {
    auto receiver = trim(value);
    if (receiver.empty() || receiver.front() != '/') {
        receiver = lowercase(receiver);
    }
    if (!platform::is_valid_receiver(receiver)) {
        return false;
    }
    result = receiver;
    return true;
}

bool parse_baud(const std::string& value, int& result) {
    const auto normalized = lowercase(trim(value));
    if (normalized == "auto") {
        result = 0;
        return true;
    }
    for (const int baud : platform::kBaudRates) {
        if (normalized == std::to_string(baud)) {
            result = baud;
            return true;
        }
    }
    return false;
}

struct Entry {
    const char* section;
    const char* key;
    std::string value;
};

std::vector<Entry> entries_of(const ApplicationConfig& c) {
    return {
        {"application", "dark_mode", c.dark_mode ? "yes" : "no"},
        {"application", "start_page", choice_name(kStartPageNames, c.start_page)},
        {"application", "last_page", c.last_page},
        {"display", "speed_unit", choice_name(kSpeedUnitNames, c.speed_unit)},
        {"display", "coordinates", choice_name(kCoordinateNames, c.coordinates)},
        {"display", "sky_prn", c.sky_prn ? "yes" : "no"},
        {"gnss", "receiver", c.receiver},
        {"gnss", "baud", c.baud == 0 ? "auto" : std::to_string(c.baud)},
        {"gnss", "last_baud", c.last_baud == 0 ? "" : std::to_string(c.last_baud)},
        {"gnss", "auto_satellite_output", c.auto_satellite_output ? "yes" : "no"},
        {"gnss", "record_nmea", c.record_nmea ? "yes" : "no"},
        {"map", "hidden", c.map_hidden},
    };
}

} // namespace

bool load_application_config(const std::string& path,
                             ApplicationConfig& config,
                             std::string& error) {
    error.clear();
    std::ifstream input(path);
    if (!input) {
        error = "could not open file";
        return false;
    }

    std::string section;
    std::string line;
    std::size_t line_number = 0;
    while (std::getline(input, line)) {
        ++line_number;
        line = trim(line);
        if (line.empty() || line.front() == '#' || line.front() == ';') {
            continue;
        }
        if (line.front() == '[' && line.back() == ']') {
            section = lowercase(trim(line.substr(1, line.size() - 2)));
            continue;
        }
        const auto separator = line.find('=');
        if (separator == std::string::npos) {
            continue;
        }
        const auto key = lowercase(trim(line.substr(0, separator)));
        const auto value = line.substr(separator + 1);
        bool ok = true;
        if (section == "application" && key == "dark_mode") {
            ok = parse_bool(value, config.dark_mode);
        }
        else if (section == "application" && key == "start_page") {
            ok = parse_choice(value, kStartPageNames, config.start_page);
        }
        else if (section == "application" && key == "last_page") {
            config.last_page = lowercase(trim(value));
        }
        else if (section == "display" && key == "speed_unit") {
            ok = parse_choice(value, kSpeedUnitNames, config.speed_unit);
        }
        else if (section == "display" && key == "coordinates") {
            ok = parse_choice(value, kCoordinateNames, config.coordinates);
        }
        else if (section == "display" && key == "sky_prn") {
            ok = parse_bool(value, config.sky_prn);
        }
        else if (section == "gnss" && key == "receiver") {
            ok = parse_receiver(value, config.receiver);
        }
        else if (section == "gnss" && key == "baud") {
            ok = parse_baud(value, config.baud);
        }
        else if (section == "gnss" && key == "last_baud") {
            if (trim(value).empty()) {
                config.last_baud = 0;
            }
            else {
                ok = parse_baud(value, config.last_baud);
            }
        }
        else if (section == "gnss" && key == "auto_satellite_output") {
            ok = parse_bool(value, config.auto_satellite_output);
        }
        else if (section == "gnss" && key == "record_nmea") {
            ok = parse_bool(value, config.record_nmea);
        }
        else if (section == "map" && key == "hidden") {
            config.map_hidden = lowercase(trim(value));
        }
        if (!ok) {
            // Keep reading: one bad value should not discard the rest.
            if (error.empty()) {
                error = "invalid " + key + " value at line " + std::to_string(line_number);
            }
        }
    }
    return error.empty();
}

bool save_application_config(const std::string& path,
                             const ApplicationConfig& config,
                             std::string& error) {
    error.clear();

    const std::filesystem::path config_path(path);
    const auto parent = config_path.parent_path();
    if (!parent.empty()) {
        std::error_code filesystem_error;
        std::filesystem::create_directories(parent, filesystem_error);
        if (filesystem_error) {
            error = "could not create parent directory: " + filesystem_error.message();
            return false;
        }
    }

    std::vector<std::string> lines;
    {
        std::ifstream input(path);
        std::string line;
        while (std::getline(input, line)) {
            lines.push_back(line);
        }
    }

    const auto entries = entries_of(config);
    std::vector<bool> written(entries.size(), false);
    std::vector<std::string> updated;
    std::string section;
    bool in_section = false;

    // Append the entries of the current section that were not in the file.
    const auto flush_section = [&]() {
        if (!in_section) {
            return;
        }
        // Insert before trailing blank lines of the section.
        size_t insert_at = updated.size();
        while (insert_at > 0 && trim(updated[insert_at - 1]).empty()) {
            --insert_at;
        }
        std::vector<std::string> missing;
        for (size_t i = 0; i < entries.size(); ++i) {
            if (!written[i] && section == entries[i].section) {
                missing.push_back(std::string(entries[i].key) + "=" + entries[i].value);
                written[i] = true;
            }
        }
        updated.insert(updated.begin() + static_cast<std::ptrdiff_t>(insert_at), missing.begin(), missing.end());
    };

    for (const auto& current_line : lines) {
        const auto normalized = trim(current_line);
        if (normalized.size() >= 2 && normalized.front() == '[' && normalized.back() == ']') {
            flush_section();
            section = lowercase(trim(normalized.substr(1, normalized.size() - 2)));
            in_section = true;
            updated.push_back(current_line);
            continue;
        }
        bool replaced = false;
        for (size_t i = 0; i < entries.size() && in_section; ++i) {
            if (section == entries[i].section && is_key(current_line, entries[i].key)) {
                if (!written[i]) {
                    updated.push_back(std::string(entries[i].key) + "=" + entries[i].value);
                    written[i] = true;
                }
                replaced = true;  // drop duplicates
                break;
            }
        }
        if (!replaced) {
            updated.push_back(current_line);
        }
    }
    flush_section();

    // Sections that did not exist yet.
    for (size_t i = 0; i < entries.size(); ++i) {
        if (written[i]) {
            continue;
        }
        if (!updated.empty() && !trim(updated.back()).empty()) {
            updated.emplace_back();
        }
        updated.push_back(std::string("[") + entries[i].section + "]");
        for (size_t j = i; j < entries.size(); ++j) {
            if (!written[j] && std::string(entries[j].section) == entries[i].section) {
                updated.push_back(std::string(entries[j].key) + "=" + entries[j].value);
                written[j] = true;
            }
        }
    }

    // Write a temporary file and rename it, so a crash never leaves half a file.
    const std::string temporary = path + ".tmp";
    {
        std::ofstream output(temporary, std::ios::trunc);
        if (!output) {
            error = "could not open file for writing";
            return false;
        }
        for (const auto& updated_line : updated) {
            output << updated_line << '\n';
        }
        output.flush();
        if (!output) {
            error = "failed while writing file";
            return false;
        }
    }
    std::error_code rename_error;
    std::filesystem::rename(temporary, path, rename_error);
    if (rename_error) {
        error = "could not replace file: " + rename_error.message();
        return false;
    }
    return true;
}

} // namespace app
