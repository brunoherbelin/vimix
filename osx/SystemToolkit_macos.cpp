/*
 * This file is part of vimix - video live mixer
 *
 * **Copyright** (C) 2019-2025 Bruno Herbelin <bruno.herbelin@gmail.com>
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program. If not, see <https://www.gnu.org/licenses/>.
**/

#include <mach-o/dyld.h>
#include <limits.h>
#include <stdlib.h>

#include "Toolkit/SystemToolkit.h"

// macOS implementation of SystemToolkit::executable_directory()
// (_NSGetExecutablePath is a C API: no need for Objective-C)
std::string SystemToolkit::executable_directory()
{
    char exe[PATH_MAX];
    char real[PATH_MAX];
    uint32_t size = sizeof(exe);
    if (_NSGetExecutablePath(exe, &size) != 0)
        return std::string();
    return SystemToolkit::path_filename(std::string(realpath(exe, real) ? real : exe));
}
