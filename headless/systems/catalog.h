// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <atomic>
#include <cctype>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Nightshade::Systems {

// Stable storage identifiers. Never use the presentation order as a settings/save key.
enum class System : std::uint8_t {
    switch1, switch2, wiiu, n3ds, nds, gamecube, wii, nes, fds, vs,
    snes, satellaview, n64, gb, gbc, gba, sgb, virtualboy, pokemini, gamewatch, ique,
    ps2, ps3, ps1, psp, genesis, mastersystem, gamegear, segacd, saturn, dreamcast, pcengine, neogeo, psvita,
};
enum class Engine : std::uint8_t { eden, cemu, azahar, melonds, dolphin, libretro, pcsx2, rpcs3, vita3k };
enum class Status : std::uint8_t { planned, development, console_verified };
struct Descriptor {
    System system;
    std::string_view id;
    std::string_view name;
    std::string_view short_name;
    Engine engine;
    // Delimited extensions avoid substring matches (.nes.backup is not a game).
    std::string_view extensions;
    std::string_view core;
    Status status = Status::planned;
};
inline constexpr std::array<Descriptor, 34> kSystems{{
    {System::switch1, "switch", "Nintendo Switch", "Switch", Engine::eden, "|nsp|xci|nsz|xcz|nro|nso|nca|nax|kip|", "eden", Status::console_verified},
    {System::switch2, "switch2", "Nintendo Switch 2", "Switch 2", Engine::eden, "|nup|", "eden-nx2", Status::development},
    {System::wiiu, "wiiu", "Wii U", "Wii U", Engine::cemu, "|wua|wud|wux|rpx|wuhb|", "cemu"},
    {System::n3ds, "3ds", "Nintendo 3DS", "3DS", Engine::azahar, "|3ds|cci|cxi|app|3dsx|elf|zcci|zcxi|z3dsx|", "azahar", Status::development},
    {System::nds, "ds", "Nintendo DS", "DS", Engine::libretro, "|nds|srl|", "melondsds", Status::development},
    {System::gamecube, "gamecube", "Nintendo GameCube", "GameCube", Engine::dolphin, "|iso|gcm|rvz|ciso|gcz|wia|dol|", "dolphin"},
    {System::wii, "wii", "Nintendo Wii", "Wii", Engine::dolphin, "|iso|rvz|ciso|gcz|wia|wbfs|wad|dol|", "dolphin"},
    {System::nes, "nes", "Nintendo Entertainment System", "NES", Engine::libretro, "|nes|unf|unif|zip|7z|", "fceumm", Status::development},
    {System::fds, "fds", "Famicom Disk System", "Famicom Disk", Engine::libretro, "|fds|", "fceumm", Status::development},
    {System::vs, "vs", "Nintendo VS. System", "VS. System", Engine::libretro, "|nes|zip|7z|", "mesen", Status::development},
    {System::snes, "snes", "Super Nintendo", "SNES", Engine::libretro, "|sfc|smc|zip|7z|", "bsnes", Status::development},
    {System::satellaview, "satellaview", "Satellaview", "Satellaview", Engine::libretro, "|bs|sfc|smc|zip|7z|", "mesens", Status::development},
    {System::n64, "n64", "Nintendo 64", "Nintendo 64", Engine::libretro, "|n64|z64|v64|", "mupen64plus_next", Status::development},
    {System::gb, "gb", "Game Boy", "Game Boy", Engine::libretro, "|gb|zip|7z|", "mgba", Status::development},
    {System::gbc, "gbc", "Game Boy Color", "Game Boy Color", Engine::libretro, "|gbc|gb|zip|7z|", "mgba", Status::development},
    {System::gba, "gba", "Game Boy Advance", "Game Boy Advance", Engine::libretro, "|gba|zip|7z|", "mgba", Status::development},
    {System::sgb, "sgb", "Super Game Boy", "Super Game Boy", Engine::libretro, "|gb|gbc|", "mgba", Status::development},
    {System::virtualboy, "virtualboy", "Virtual Boy", "Virtual Boy", Engine::libretro, "|vb|vboy|", "mednafen_vb", Status::development},
    {System::pokemini, "pokemini", "Pokemon mini", "Pokemon mini", Engine::libretro, "|min|", "pokemini", Status::development},
    {System::gamewatch, "gamewatch", "Game & Watch", "Game & Watch", Engine::libretro, "|mgw|zip|7z|", "gw", Status::development},
    {System::ique, "ique", "iQue Player", "iQue Player", Engine::libretro, "|z64|n64|v64|", "mupen64plus_next"},
    // Planned: listed and refused at launch until their engines exist (NativeCoreIncluded).
    // Disc images and structurally recognized standalone PS2SDK ELF homebrew.
    // A .cue/.mds companion is part of its disc. BIOS and memory-card dumps can share disc suffixes.
    // Before any PS2 engine may start a file, check that it is a real disc image (ISO9660
    // header or SYSTEM.CNF).
    {System::ps2, "ps2", "PlayStation 2", "PS2", Engine::pcsx2, "|iso|chd|cso|zso|gz|bin|img|mdf|nrg|elf|", "pcsx2"},
    // Also PS3_GAME/PARAM.SFO (disc) and PARAM.SFO + USRDIR/EBOOT.BIN (installed) folders.
    {System::ps3, "ps3", "PlayStation 3", "PS3", Engine::rpcs3, "|iso|elf|", "rpcs3"},
    // Disc systems list the cue or other descriptor when tracks are separate files.
    {System::ps1, "ps1", "PlayStation", "PlayStation", Engine::libretro, "|cue|chd|pbp|", "swanstation", Status::development},
    {System::psp, "psp", "PlayStation Portable", "PSP", Engine::libretro, "|iso|cso|chd|pbp|elf|", "ppsspp", Status::development},
    {System::genesis, "genesis", "Sega Genesis / Mega Drive", "Genesis / Mega Drive", Engine::libretro, "|md|gen|smd|bin|zip|7z|", "blastem", Status::development},
    {System::mastersystem, "mastersystem", "Sega Master System", "Master System", Engine::libretro, "|sms|zip|7z|", "gearsystem", Status::development},
    {System::gamegear, "gamegear", "Sega Game Gear", "Game Gear", Engine::libretro, "|gg|zip|7z|", "gearsystem", Status::development},
    {System::segacd, "segacd", "Sega CD / Mega-CD", "Sega CD / Mega-CD", Engine::libretro, "|cue|chd|", "blastem", Status::development},
    {System::saturn, "saturn", "Sega Saturn", "Saturn", Engine::libretro, "|cue|chd|ccd|mds|", "mednafen_saturn", Status::development},
    {System::dreamcast, "dreamcast", "Sega Dreamcast", "Dreamcast", Engine::libretro, "|gdi|cdi|chd|elf|", "flycast", Status::development},
    {System::pcengine, "pcengine", "PC Engine / TurboGrafx-16", "PC Engine / TG-16", Engine::libretro, "|pce|tg16|sgx|cue|chd|zip|7z|", "mednafen_pce", Status::development},
    {System::neogeo, "neogeo", "Neo Geo", "Neo Geo", Engine::libretro, "|neo|zip|7z|", "geolith", Status::development},
    {System::psvita, "psvita", "PlayStation Vita", "PS Vita", Engine::vita3k, "|vpk|", "vita3k", Status::development},
}};
inline constexpr const Descriptor* Find(std::string_view id) {
    for (const auto& descriptor : kSystems) if (descriptor.id == id) return &descriptor;
    return nullptr;
}
inline constexpr const Descriptor& Describe(System system) {
    for (const auto& descriptor : kSystems) if (descriptor.system == system) return descriptor;
    return kSystems.front();
}
inline std::string Extension(std::string_view filename) {
    const auto slash = filename.rfind('/');
    if (slash != filename.npos) filename.remove_prefix(slash + 1);
    const auto dot = filename.rfind('.');
    if (dot == filename.npos || dot == 0 || dot + 1 == filename.size()) return {};
    auto extension = std::string(filename.substr(dot + 1));
    for (char& character : extension)
        character = static_cast<char>(std::tolower(static_cast<unsigned char>(character)));
    return extension;
}
inline bool HasExtension(const Descriptor& system, std::string_view extension) {
    if (extension.empty() || extension.find('|') != extension.npos) return false;
    return system.extensions.find("|" + std::string(extension) + "|") != std::string_view::npos;
}
inline bool Accepts(System system, std::string_view filename) {
    const auto& descriptor = Describe(system);
    return descriptor.system == system && HasExtension(descriptor, Extension(filename));
}
// An archive member name, relative to the archive root. This matches the ROM types
// the selected core can receive in memory and filters out auxiliary entries.
bool AcceptsArchiveMember(System system, std::string_view filename);

struct Root {
    System system = System::switch1;
    std::string id;   // Stable within this system, even when its drive or path changes.
    std::string path; // Absolute path. Files below it are never changed by the scanner.
};
struct Identity {
    System system = System::switch1;
    std::string root;
    std::string relative;
};
inline constexpr std::string_view kPrefix = "nightshade-system:";
inline bool IsSystemKey(std::string_view key) { return key.starts_with(kPrefix); }
inline bool ValidRootId(std::string_view id) {
    if (id.empty() || id.size() > 64) return false;
    for (char c : id) if (!(c >= 'a' && c <= 'z') && !(c >= '0' && c <= '9') && c != '-' && c != '_') return false;
    return true;
}
inline bool ValidRelativePath(std::string_view path) {
    if (path.empty() || path.size() > 4096 || path.front() == '/' || path.back() == '/') return false;
    for (unsigned char c : path) if (c < 32 || c == 127 || c == '\\') return false;
    while (!path.empty()) {
        const auto slash = path.find('/');
        const auto part = path.substr(0, slash);
        if (part.empty() || part == "." || part == "..") return false;
        if (slash == path.npos) break;
        path.remove_prefix(slash + 1);
    }
    return true;
}
inline std::string Key(const Identity& identity) {
    if (!ValidRootId(identity.root) || !ValidRelativePath(identity.relative)) return {};
    for (const auto& d : kSystems) if (d.system == identity.system)
        return std::string(kPrefix) + std::string(d.id) + ":" + identity.root + ":" + identity.relative;
    return {};
}
inline std::optional<Identity> ParseKey(std::string_view key) {
    if (!IsSystemKey(key)) return {};
    key.remove_prefix(kPrefix.size());
    const auto first = key.find(':');
    if (first == key.npos) return {};
    const auto* descriptor = Find(key.substr(0, first));
    if (!descriptor) return {};
    key.remove_prefix(first + 1);
    const auto second = key.find(':');
    if (second == key.npos || !ValidRootId(key.substr(0, second)) || !ValidRelativePath(key.substr(second + 1))) return {};
    return Identity{descriptor->system, std::string(key.substr(0, second)), std::string(key.substr(second + 1))};
}

struct Game {
    System system = System::switch1;
    std::string key;
    std::string path;
    std::string name;
    std::string format;
    std::string cover;
    std::uintmax_t bytes = 0;
    bool folder = false;
};
enum class Problem { invalid_root, duplicate_root, inaccessible, limit, cancelled };
struct Issue { Problem problem; std::string path; std::string detail; };
struct ScanResult { std::vector<Game> games; std::vector<Issue> issues; };
struct ScanOptions {
    std::size_t max_entries = 50000;
    std::size_t max_games = 10000;
    unsigned max_depth = 8;
    const std::atomic<bool>* stop = nullptr;
};
class ProbeCache;
// No extension guessing across systems: a .gb under sgb belongs to Super Game Boy, and
// an .iso under gamecube cannot silently become a Wii game. Does not follow child symlinks.
ScanResult Scan(const std::vector<Root>& roots, const ScanOptions& options = {}, ProbeCache* cache = nullptr);
// Re-resolve immediately before launch: removed media and symlinks changed since a scan
// must not launch a different file. Empty for unknown, ambiguous or inaccessible roots.
std::optional<Game> Resolve(std::string_view key, const std::vector<Root>& roots);
struct PreparedHomebrew3ds {
    Game game;
    std::vector<std::uint8_t> image;
};
// Prepare the exact bytes of a selected plain Nintendo 3DS homebrew program.
// Keep the returned bytes unchanged when passing them to an emulator.
std::optional<PreparedHomebrew3ds> PrepareHomebrew3ds(std::string_view key, const std::vector<Root>& roots);
std::vector<Root> DefaultRoots(const std::string& data);

} // namespace Nightshade::Systems
