// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#include "catalog.h"
#include "frontend_media.h"
#include "optical_disc.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <set>
#include <system_error>

namespace Nightshade::Systems {
namespace {
namespace fs = std::filesystem;
std::string Lower(std::string value) {
    for (char& c : value) if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    return value;
}
bool Regular(const fs::path& path) {
    std::error_code error;
    return fs::is_regular_file(fs::symlink_status(path, error)) && !error;
}
bool Directory(const fs::path& path) {
    std::error_code error;
    return fs::is_directory(fs::symlink_status(path, error)) && !error;
}
bool Present(const fs::path& path) { // any entry, including a link, without following it
    std::error_code error;
    return fs::exists(fs::symlink_status(path, error)) && !error;
}
// Adapted from PlayTendoh's PS5TitlePart in the Cemu title-list patch.
fs::path TitlePart(const fs::path& folder, std::string_view name) {
    const auto exact = folder / name;
    if (Present(exact)) return exact;
    fs::path match;
    std::error_code error;
    fs::directory_iterator it(folder, error), end;
    // Title roots contain a few parts. Cap fallback work on arbitrary library folders.
    for (unsigned checked = 0; !error && it != end; ++checked, it.increment(error)) {
        if (checked == 64) return {};
        const auto part = it->path();
        if (Lower(part.filename().string()) != name) continue;
        if (!match.empty()) return {}; // ambiguous spelling
        match = part;
    }
    return error ? fs::path{} : match;
}
bool GameFolder(System system, const fs::path& path) {
    if (system == System::wiiu) {
        if (!Directory(path) || !Directory(TitlePart(path, "code")) ||
            !Directory(TitlePart(path, "content"))) return false;
        const auto meta = TitlePart(path, "meta");
        return Directory(meta) && Regular(TitlePart(meta, "meta.xml"));
    }
    if (system == System::switch2)
        return Directory(path / "exefs") && Regular(path / "exefs/main") && Directory(path / "romfs");
    // Disc layout, or installed layout (PARAM.SFO beside USRDIR/EBOOT.BIN). A disc's own
    // PS3_GAME folder has the installed shape too; it is part of its disc, never a game.
    if (system == System::ps3)
        return (Directory(path / "PS3_GAME") && Regular(path / "PS3_GAME/PARAM.SFO")) ||
               (Lower(path.filename().string()) != "ps3_game" && Regular(path / "PARAM.SFO") &&
                Directory(path / "USRDIR") && Regular(path / "USRDIR/EBOOT.BIN"));
    return false;
}
bool ValidRoot(const Root& root) {
    if (!ValidRootId(root.id) || root.path.size() > 4096 || root.path.empty() || root.path[0] != '/') return false;
    for (unsigned char c : root.path) if (c < 32 || c == 127 || c == '\\') return false;
    return std::any_of(kSystems.begin(), kSystems.end(), [&](const auto& d) { return d.system == root.system; });
}
std::optional<Game> Inspect(const Root& root, const fs::path& base, const fs::path& relative) {
    const auto path = base / relative;
    Game result;
    result.system = root.system;
    result.folder = GameFolder(root.system, path);
    if (!result.folder && (!Accepts(root.system, relative.filename().string()) || !Regular(path))) return {};
    if (root.system == System::gamecube || root.system == System::wii) {
        const auto disc = ProbeOpticalDisc(path);
        if ((disc == OpticalDisc::wii && root.system == System::gamecube) ||
            (disc == OpticalDisc::gamecube && root.system == System::wii)) return {};
    }
    result.key = Key({root.system, root.id, relative.generic_string()});
    if (result.key.empty()) return {};
    result.path = path.string();
    result.name = (result.folder ? relative.filename() : relative.stem()).string();
    result.format = result.folder ? "Folder" : relative.extension().string().substr(1);
    if (!result.folder) {
        for (char& c : result.format) if (c >= 'a' && c <= 'z') c -= 'a' - 'A';
        std::error_code error;
        result.bytes = fs::file_size(path, error);
        if (error) return {};
    }
    for (const char* extension : {".png", ".jpg", ".jpeg", ".tga"}) {
        auto cover = result.folder ? path / "cover" : path.parent_path() / path.stem();
        cover += extension;
        if (Regular(cover)) { result.cover = cover.string(); break; }
    }
    return result;
}
} // namespace

bool Accepts(System system, std::string_view filename) {
    if (std::none_of(kSystems.begin(), kSystems.end(), [&](const auto& d) { return d.system == system; })) return false;
    const auto dot = filename.rfind('.');
    if (dot == filename.npos || dot == 0 || dot + 1 == filename.size()) return false;
    return Describe(system).extensions.find("|" + Lower(std::string(filename.substr(dot + 1))) + "|") != std::string_view::npos;
}

std::optional<Game> Resolve(std::string_view key, const std::vector<Root>& roots) {
    const auto identity = ParseKey(key);
    if (!identity) return {};
    const Root* found = nullptr;
    for (const Root& root : roots) if (root.system == identity->system && root.id == identity->root) {
        if (found || !ValidRoot(root)) return {};
        found = &root;
    }
    if (!found) return {};
    std::error_code error;
    const auto base = fs::canonical(found->path, error);
    if (error || !Directory(base)) return {};
    // Reject a symlink in every component, including the file itself. This also prevents
    // a path replaced with an external directory link after the list was displayed.
    fs::path current = base;
    for (const auto& part : fs::path(identity->relative)) {
        current /= part;
        const auto status = fs::symlink_status(current, error);
        if (error || fs::is_symlink(status)) return {};
    }
    return Inspect(*found, base, identity->relative);
}

ScanResult Scan(const std::vector<Root>& roots, const ScanOptions& options) {
    ScanResult result;
    std::size_t visited = 0;
    std::set<std::string> physical;
    bool stopped = false;
    const auto check_stop = [&] {
        if (options.stop && options.stop->load()) {
            if (!stopped) result.issues.push_back({Problem::cancelled, {}, "Scan cancelled"});
            stopped = true;
        }
        return stopped;
    };
    const auto limit = [&](const std::string& path) {
        result.issues.push_back({Problem::limit, path, "Library scan limit reached"});
        stopped = true;
    };
    for (const Root& root : roots) {
        if (check_stop()) break;
        if (!ValidRoot(root)) {
            result.issues.push_back({Problem::invalid_root, root.path, "Invalid system or library root"});
            continue;
        }
        if (std::count_if(roots.begin(), roots.end(), [&](const auto& other) {
                return other.system == root.system && other.id == root.id;
            }) != 1) {
            result.issues.push_back({Problem::duplicate_root, root.path, "Duplicate root ID for this system"});
            continue;
        }
        std::error_code error;
        const fs::path base = fs::canonical(root.path, error);
        if (error || !Directory(base)) {
            result.issues.push_back({Problem::inaccessible, root.path, "Games folder is not accessible"});
            continue;
        }
        const auto walk = [&](auto&& self, const fs::path& relative, unsigned depth) -> void {
            if (check_stop()) return;
            std::error_code ec;
            std::vector<fs::directory_entry> entries;
            fs::directory_iterator iterator(base / relative, ec), end;
            if (ec) {
                result.issues.push_back({Problem::inaccessible, (base / relative).string(), ec.message()});
                return;
            }
            while (iterator != end) {
                if (check_stop()) return;
                if (visited >= options.max_entries) { limit((base / relative).string()); return; }
                ++visited;
                entries.push_back(*iterator);
                iterator.increment(ec);
                if (ec) {
                    result.issues.push_back({Problem::inaccessible, (base / relative).string(), ec.message()});
                    break;
                }
            }
            std::sort(entries.begin(), entries.end(), [](const auto& a, const auto& b) { return a.path() < b.path(); });
            const bool frontend_collection = Regular(base / relative / "gamelist.xml");
            for (const auto& entry : entries) {
                if (check_stop()) return;
                const auto name = entry.path().filename().string();
                if (name.empty() || name.front() == '.') continue;
                const auto status = entry.symlink_status(ec);
                if (ec || fs::is_symlink(status)) continue;
                const auto child = relative / name;
                if (!ValidRelativePath(child.generic_string())) continue;
                if (auto game = Inspect(root, base, child)) {
                    // Overlapping roots of the same system show one copy. Different systems
                    // can intentionally use the same cartridge (GB and Super Game Boy).
                    const auto unique = std::string(Describe(root.system).id) + ":" + game->path;
                    if (!physical.insert(unique).second) continue;
                    if (result.games.size() >= options.max_games) { limit(root.path); return; }
                    result.games.push_back(std::move(*game));
                } else if (fs::is_directory(status)) {
                    // Leave generic game folders such as "images" alone outside known front-end collections.
                    if ((frontend_collection && MediaFolder(name)) || Lower(name) == "downloaded_media") continue;
                    // A PS3 folder with PARAM.SFO that is not a game (DLC, game data, a disc's
                    // PS3_GAME) holds no games and must not use up the budget shared by all roots.
                    if (root.system == System::ps3 && Present(entry.path() / "PARAM.SFO")) continue;
                    if (depth < options.max_depth) self(self, child, depth + 1);
                    else result.issues.push_back({Problem::limit, entry.path().string(), "Folder depth limit reached"});
                }
            }
        };
        walk(walk, {}, 0);
    }
    std::sort(result.games.begin(), result.games.end(), [](const Game& a, const Game& b) {
        const auto left = Lower(a.name), right = Lower(b.name);
        return left == right ? a.key < b.key : left < right;
    });
    return result;
}

std::vector<Root> DefaultRoots(const std::string& data) {
    std::vector<Root> roots;
    // Switch retains Nightshade's existing configurable roms folder and metadata reader.
    for (const auto& system : kSystems) if (system.system != System::switch1)
        roots.push_back({system.system, "default", data + "/systems/" + std::string(system.id) + "/games"});
    return roots;
}
} // namespace Nightshade::Systems
