/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "map_library.h"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <filesystem>
#include <fstream>

namespace model {

bool MapFile::contains(double latitude, double longitude) const {
    return latitude >= header.south && latitude <= header.north && longitude >= header.west &&
           longitude <= header.east;
}

double MapFile::area() const {
    return (header.north - header.south) * (header.east - header.west);
}

std::string MapLibrary::default_directory() {
    const char* directory = std::getenv("GNSS_INFO_MAPS");
    if (directory && *directory) {
        return directory;
    }
    const char* home = std::getenv("HOME");
    return std::string(home ? home : "") + "/maps";
}

void MapLibrary::scan(const std::string& directory) {
    namespace fs = std::filesystem;
    files_.clear();
    problems_.clear();
    std::error_code ec;
    for (fs::directory_iterator it(directory, ec), end; !ec && it != end; it.increment(ec)) {
        const auto& path = it->path();
        std::error_code type_error;
        if (path.extension() != ".pmtiles" || !it->is_regular_file(type_error)) {
            continue;
        }
        std::array<char, PmTilesHeader::kSize> bytes{};
        std::ifstream in(path, std::ios::binary);
        in.read(bytes.data(), bytes.size());
        try {
            if (!in) {
                throw MapError("cannot be read");
            }
            files_.push_back({path.string(), path.stem().string(),
                              PmTilesHeader::parse(reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size())});
        }
        catch (const MapError& e) {
            problems_.push_back(path.filename().string() + ": " + e.what());
        }
    }
    std::sort(files_.begin(), files_.end(), [](const MapFile& a, const MapFile& b) { return a.path < b.path; });
    std::sort(problems_.begin(), problems_.end());
}

const MapFile* MapLibrary::best_for(double latitude, double longitude) const {
    const MapFile* best = nullptr;
    for (const auto& file : files_) {
        if (file.contains(latitude, longitude) && (!best || file.area() < best->area())) {
            best = &file;
        }
    }
    return best;
}

}  // namespace model
