// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#include "discovery.h"
#include "frontend_media.h"

#include <algorithm>
#include <filesystem>
#include <map>
#include <system_error>

namespace Nightshade::Systems {
namespace {
std::string_view WithoutTrailingSeparators(std::string_view path) {
    while (path.size() > 1 && path.back() == '/') path.remove_suffix(1);
    return path;
}
}

// The component-boundary check and preference for already configured
// folders are adapted from PlayTendoh's port/app/found_folders.h
// at 404d32e20a9d418aecf64cfe1038e067ba2bb421 (GPL-3.0-or-later).
bool FolderContains(std::string_view path, std::string_view folder) {
    if (!path.starts_with('/') || !folder.starts_with('/')) return false;
    path = WithoutTrailingSeparators(path);
    folder = WithoutTrailingSeparators(folder);
    return folder == "/" || (path.starts_with(folder) && (path.size() == folder.size() || path[folder.size()] == '/'));
}

bool RootScansFolder(std::string_view path, std::string_view root) {
    if (!FolderContains(path, root)) return false;
    path = WithoutTrailingSeparators(path);
    root = WithoutTrailingSeparators(root);
    if (path == root) return true;
    auto remaining = path.substr(root.size() + (root == "/" ? 0 : 1));
    auto parent = std::filesystem::path(root);
    constexpr std::string_view downloaded_media = "downloaded_media";
    constexpr unsigned max_depth = ScanOptions{}.max_depth;
    for (unsigned depth = 1; depth <= max_depth; ++depth) {
        const auto slash = remaining.find('/');
        const auto component = remaining.substr(0, slash);
        if (component.empty() || component.front() == '.') return false;
        if (std::equal(component.begin(), component.end(), downloaded_media.begin(), downloaded_media.end(),
                       [](char c, char lower) { return (c >= 'A' && c <= 'Z' ? c + 'a' - 'A' : c) == lower; }))
            return false;
        if (MediaFolder(component)) {
            std::error_code error;
            const auto status = std::filesystem::symlink_status(parent / "gamelist.xml", error);
            if (!error && std::filesystem::is_regular_file(status)) return false;
        }
        if (slash == remaining.npos) return true;
        parent /= component;
        remaining.remove_prefix(slash + 1);
    }
    return false;
}

DiscoveryResult SuggestGameFolders(System system, const std::string& selected,
                                   const std::vector<Root>& known, const ScanOptions& options, ProbeCache* cache) {
    namespace fs = std::filesystem;
    const auto fail = [](const char* message) -> DiscoveryResult { return {{}, message, false}; };
    const auto cancelled = [&] { return options.stop && options.stop->load(); };
    constexpr auto cancellation = "Game folder discovery was cancelled.";
    if (cancelled()) return fail(cancellation);
    if (Describe(system).system != system || system == System::switch1)
        return fail("Choose a system with its own game folders.");
    if (selected.size() < 2 || selected.size() > 4096 || selected.front() != '/' ||
        !ValidRelativePath(std::string_view(selected).substr(1)))
        return fail("Choose an absolute game folder below the storage root.");

    const fs::path chosen(selected);
    auto current = chosen.root_path();
    std::error_code error;
    for (const auto& component : chosen.relative_path()) {
        if (cancelled()) return fail(cancellation);
        current /= component;
        const auto status = fs::symlink_status(current, error);
        if (error || !fs::is_directory(status))
            return fail("The selected folder must be readable without following symbolic links.");
    }
    const auto base = fs::canonical(chosen, error);
    if (error || base == base.root_path())
        return fail("The selected game folder is not accessible.");
    const auto canonical = base.generic_string();
    if (canonical.size() > 4096 || !ValidRelativePath(std::string_view(canonical).substr(1)))
        return fail("The selected game folder has an unsupported path.");

    std::vector<std::string> registered;
    for (const auto& root : known) {
        if (cancelled()) return fail(cancellation);
        if (root.system != system || !ValidRootId(root.id) || !std::string_view(root.path).starts_with('/') ||
            !ValidRelativePath(std::string_view(root.path).substr(1))) continue;
        const auto folder = fs::canonical(root.path, error);
        if (error || folder == folder.root_path() || !fs::is_directory(folder, error) || error) continue;
        const auto path = folder.generic_string();
        if (std::find(registered.begin(), registered.end(), path) == registered.end())
            registered.push_back(path);
    }
    const auto covered = [&](std::string_view path) {
        return std::any_of(registered.begin(), registered.end(),
                           [&](const auto& folder) { return RootScansFolder(path, folder); });
    };
    if (std::find(registered.begin(), registered.end(), canonical) != registered.end())
        return cancelled() ? fail(cancellation) : DiscoveryResult{};

    const auto scanned = Scan({{system, "discovery", canonical}}, options, cache);
    if (cancelled()) return fail(cancellation);
    DiscoveryResult result;
    for (const auto& issue : scanned.issues) {
        if (issue.problem == Problem::cancelled) return fail(cancellation);
        if (issue.problem == Problem::invalid_root || issue.problem == Problem::duplicate_root ||
            (issue.problem == Problem::inaccessible && issue.path == canonical))
            return fail("The selected game folder could not be read.");
        result.limited = true;
    }

    // Path comparison sorts whole components, so a folder's descendants are
    // adjacent even when a sibling's name begins with the same text.
    std::map<fs::path, std::size_t> candidates;
    for (const auto& game : scanned.games) {
        if (cancelled()) return fail(cancellation);
        ++candidates[fs::path(game.path).parent_path()];
    }
    for (const auto& [folder, count] : candidates) {
        if (cancelled()) return fail(cancellation);
        const auto path = folder.generic_string();
        if (covered(path)) continue;
        if (!result.folders.empty() && FolderContains(path, result.folders.back().path))
            result.folders.back().games += count;
        else
            result.folders.push_back({path, count});
    }
    return result;
}

} // namespace Nightshade::Systems
