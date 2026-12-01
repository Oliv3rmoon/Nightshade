// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "catalog.h"

namespace Nightshade::Systems {
struct LibraryRoots {
    // Legacy defaults and manual roots keep priority. Managed roots follow.
    std::vector<Root> roots;
    // Includes offline or overlapping folders so they can always be forgotten.
    std::vector<Root> managed;
    std::string error;
};

LibraryRoots ReadLibraryRoots(const std::string& data_directory);
bool ChangeLibraryRoot(const std::string& data_directory, System system, const std::string& path,
                       bool add, std::string& error);
} // namespace Nightshade::Systems
