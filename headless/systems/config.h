// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "catalog.h"
#include <nlohmann/json.hpp>
#include <set>

namespace Nightshade::Systems {
struct Configuration {
    std::vector<Root> roots;
    std::string error;
};
// An absent file uses DefaultRoots; an existing, malformed file must be reported, not
// silently ignored. Entries replace that system's defaults, leaving other systems alone.
inline Configuration ParseConfiguration(std::string_view text, const std::string& data) {
    Configuration result{DefaultRoots(data), {}};
    const auto fail = [&](const std::string& reason) -> Configuration { return {{}, reason}; };
    if (text.size() > 65536) return fail("systems.json is too large (64 KiB maximum).");
    const auto document = nlohmann::json::parse(text, nullptr, false);
    if (!document.is_object() || !document.contains("version") || document["version"] != 1 ||
        !document.contains("roots") || !document["roots"].is_array())
        return fail("systems.json needs version 1 and a roots array.");
    if (document["roots"].size() > 64) return fail("systems.json allows at most 64 game folders.");
    std::set<System> replaced;
    std::set<std::string> identities;
    std::vector<Root> configured;
    for (const auto& item : document["roots"]) {
        if (!item.is_object() || !item.contains("system") || !item["system"].is_string() ||
            !item.contains("id") || !item["id"].is_string() ||
            !item.contains("path") || !item["path"].is_string())
            return fail("Each game folder needs system, id and path strings.");
        const auto system = item["system"].get<std::string>();
        const auto* descriptor = Find(system);
        if (!descriptor || descriptor->system == System::switch1)
            return fail("Unknown system, or Switch folder must be set in Game files: " + system);
        Root root{descriptor->system, item["id"].get<std::string>(), item["path"].get<std::string>()};
        if (!ValidRootId(root.id)) return fail("Game folder IDs use 1-64 lowercase letters, digits, '-' or '_'.");
        if (root.path.size() < 2 || root.path.size() > 4096 || root.path.front() != '/' ||
            !ValidRelativePath(std::string_view(root.path).substr(1)))
            return fail("Each game folder needs an absolute path without '.' or '..' components.");
        if (!identities.insert(system + ":" + root.id).second)
            return fail("Duplicate game folder ID for " + system + ": " + root.id);
        replaced.insert(root.system);
        configured.push_back(std::move(root));
    }
    std::erase_if(result.roots, [&](const Root& root) { return replaced.contains(root.system); });
    result.roots.insert(result.roots.end(), configured.begin(), configured.end());
    return result;
}
} // namespace Nightshade::Systems
