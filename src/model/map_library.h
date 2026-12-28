/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * The map files (*.pmtiles) in one directory, and which of them to show.
 */

#pragma once

#include "pmtiles.h"

#include <string>
#include <vector>

namespace model {

struct MapFile {
    std::string path;
    std::string name;  // file name without the extension
    PmTilesHeader header;

    bool contains(double latitude, double longitude) const;
    double area() const;  // square degrees, only for comparing
};

class MapLibrary {
public:
    // ~/maps, or $GNSS_INFO_MAPS.
    static std::string default_directory();

    // Reads only the headers. Files that are no vector map go to problems().
    void scan(const std::string& directory);

    const std::vector<MapFile>& files() const { return files_; }
    const std::vector<std::string>& problems() const { return problems_; }  // "name: reason"

    // The smallest map around the place, as a map of one area is usually more
    // detailed than that of a country; nullptr when none covers it.
    const MapFile* best_for(double latitude, double longitude) const;

private:
    std::vector<MapFile> files_;
    std::vector<std::string> problems_;
};

}  // namespace model
