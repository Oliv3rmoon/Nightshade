// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#include "catalog.h"
#include "frontend_media.h"
#include "optical_disc.h"

#include <algorithm>
#include <cerrno>
#include <filesystem>
#include <fcntl.h>
#include <set>
#include <sys/stat.h>
#include <system_error>
#include <unistd.h>

namespace Nightshade::Systems {
namespace {
namespace fs = std::filesystem;
std::string Lower(std::string value) {
    for (char& c : value) if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    return value;
}
std::string Extension(std::string_view filename) {
    const auto slash = filename.rfind('/');
    if (slash != filename.npos) filename.remove_prefix(slash + 1);
    const auto dot = filename.rfind('.');
    if (dot == filename.npos || dot == 0 || dot + 1 == filename.size()) return {};
    return Lower(std::string(filename.substr(dot + 1)));
}
bool HasExtension(const Descriptor& system, std::string_view extension) {
    if (extension.empty() || extension.find('|') != extension.npos) return false;
    return system.extensions.find("|" + std::string(extension) + "|") != std::string_view::npos;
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
// First local ZIP header adapted from PlayTendoh (premohq and contributors),
// port/retro/library.cpp at 2c4c55126ffdc24f27f01ee66bb07d3b8adc91e8
// and nightly 404d32e20a9d418aecf64cfe1038e067ba2bb421, GPL-3.0-or-later.
// A definitive GB/GBC hint needs one matching local and directory record.
// Other ZIP layouts remain visible for the launcher's full reader.
std::string SingleZipName(const fs::path& path) {
    const int fd = ::open(path.c_str(), O_RDONLY | O_NOFOLLOW | O_NONBLOCK);
    if (fd < 0) return {};
    struct Close { int fd; ~Close() { ::close(fd); } } close{fd};
    struct stat info{};
    unsigned char local[30]{}, central[46]{}, end[22]{};
    if (::fstat(fd, &info) || !S_ISREG(info.st_mode) ||
        info.st_size < static_cast<off_t>(sizeof local + sizeof central + sizeof end)) return {};
    const auto read_exact = [&](void* data, std::size_t count, off_t offset) {
        auto* bytes = static_cast<char*>(data);
        for (std::size_t done = 0; done < count;) {
            const auto size = ::pread(fd, bytes + done, count - done, offset + static_cast<off_t>(done));
            if (size < 0 && errno == EINTR) continue;
            if (size <= 0) return false;
            done += static_cast<std::size_t>(size);
        }
        return true;
    };
    const auto value = [](const unsigned char* bytes, unsigned size) {
        std::uint32_t result = 0;
        for (unsigned i = 0; i < size; ++i) result |= std::uint32_t{bytes[i]} << (8 * i);
        return result;
    };
    const auto end_at = info.st_size - static_cast<off_t>(sizeof end);
    if (!read_exact(end, sizeof end, end_at) || value(end, 4) != 0x06054b50 ||
        value(end + 4, 4) != 0 || value(end + 8, 4) != 0x00010001 || value(end + 20, 2)) return {};
    const auto directory_at = value(end + 16, 4);
    const auto directory_size = value(end + 12, 4);
    if (directory_size < sizeof central ||
        std::uint64_t(directory_at) + directory_size != static_cast<std::uint64_t>(end_at) ||
        !read_exact(local, sizeof local, 0) || value(local, 4) != 0x04034b50 ||
        !read_exact(central, sizeof central, directory_at) || value(central, 4) != 0x02014b50) return {};
    const auto name_size = value(local + 26, 2);
    const auto compressed = value(local + 18, 4);
    const auto attributes = value(central + 38, 4);
    const auto unix_type = (attributes >> 16) & 0170000u;
    const auto flags = value(local + 6, 2);
    const auto method = value(local + 8, 2);
    if (!name_size || name_size > 4096 || !compressed || !value(local + 22, 4) ||
        (flags & ~0x0806u) || (method != 0 && method != 8) ||
        value(central + 8, 4) != value(local + 6, 4) || value(central + 16, 4) != value(local + 14, 4) ||
        value(central + 20, 4) != compressed || value(central + 24, 4) != value(local + 22, 4) ||
        value(central + 28, 2) != name_size || value(central + 34, 2) || value(central + 42, 4) ||
        (attributes & 0x18u) || (unix_type && unix_type != 0100000u) ||
        sizeof central + name_size + value(central + 30, 2) + value(central + 32, 2) != directory_size ||
        sizeof local + name_size + value(local + 28, 2) + std::uint64_t(compressed) != directory_at) return {};
    std::string name(name_size, '\0'), directory_name(name_size, '\0');
    const auto name_at = static_cast<off_t>(directory_at) + static_cast<off_t>(sizeof central);
    if (!read_exact(name.data(), name.size(), sizeof local) ||
        !read_exact(directory_name.data(), directory_name.size(), name_at) || name != directory_name) return {};
    return name;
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
    // 7z and ZIPs without a definitive member hint stay
    // visible in its configured system and the launch reader validates the contents.
    if ((root.system == System::gb || root.system == System::gbc) && Extension(relative.filename().string()) == "zip") {
        const auto first = SingleZipName(path);
        const auto other = root.system == System::gb ? System::gbc : System::gb;
        if (AcceptsArchiveMember(other, first)) return {};
    }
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
    const auto& descriptor = Describe(system);
    return descriptor.system == system && HasExtension(descriptor, Extension(filename));
}

bool AcceptsArchiveMember(System system, std::string_view filename) {
    const auto& descriptor = Describe(system);
    if (descriptor.system != system || !HasExtension(descriptor, "zip") || !ValidRelativePath(filename) ||
        filename.starts_with('.') || filename.find("/.") != filename.npos ||
        filename.starts_with("__MACOSX/") || filename.find("/__MACOSX/") != filename.npos) return false;
    const auto extension = Extension(filename);
    // Keep GBC's loose GB compatibility. For an archive, a GB cartridge goes
    // to GB, and the observed Color-specific extensions go to GBC.
    if (system == System::gbc) return extension == "gbc" || extension == "cgb";
    return extension != "zip" && extension != "7z" && HasExtension(descriptor, extension);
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
