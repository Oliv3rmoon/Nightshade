// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "catalog.h"

namespace Nightshade::Systems {

struct FolderSuggestion {
    std::string path;
    std::size_t games;
};

struct DiscoveryResult {
    std::vector<FolderSuggestion> folders;
    std::string error;
    bool limited = false;
};

// Component-aware comparison of normalized absolute paths. Trailing separators are ignored.
bool FolderContains(std::string_view path, std::string_view folder);

// Whether the default catalog walk from root reaches path. Normalized
// absolute paths are expected, as with FolderContains.
bool RootScansFolder(std::string_view path, std::string_view root);

// Use the existing read-only, bounded catalog scan for one system. A fatal
// error or cancellation returns no suggestions. An incomplete scan can
// return useful suggestions and sets limited.
DiscoveryResult SuggestGameFolders(System system, const std::string& selected,
                                   const std::vector<Root>& known, const ScanOptions& options = {},
                                   ProbeCache* cache = nullptr);

} // namespace Nightshade::Systems
