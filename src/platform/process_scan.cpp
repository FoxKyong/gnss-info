/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "process_scan.h"

#include <cstdlib>
#include <fstream>
#include <string>

#include <dirent.h>

namespace platform {

int find_process(std::string_view name) {
    DIR* proc = ::opendir("/proc");
    if (!proc) {
        return 0;
    }
    int found = 0;
    while (const dirent* entry = ::readdir(proc)) {
        char* end = nullptr;
        const long pid = std::strtol(entry->d_name, &end, 10);
        if (pid <= 0 || *end != '\0') {
            continue;
        }
        std::ifstream comm(std::string("/proc/") + entry->d_name + "/comm");
        std::string text;
        if (comm && std::getline(comm, text) && text == name) {
            found = static_cast<int>(pid);
            break;
        }
    }
    ::closedir(proc);
    return found;
}

}  // namespace platform
