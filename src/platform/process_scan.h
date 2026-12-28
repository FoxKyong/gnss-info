/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Find a running process by its command name (/proc/<pid>/comm), without
 * starting pgrep. Other users' processes are visible as long as /proc is
 * mounted without hidepid, as on the CardputerZero.
 */

#pragma once

#include <string_view>

namespace platform {

// PID of a process whose comm equals name (at most 15 characters), or 0.
int find_process(std::string_view name);

}  // namespace platform
