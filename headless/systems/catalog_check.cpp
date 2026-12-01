// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
// Every engine flag on: a planned system must stay unavailable even in a full build.
#define NIGHTSHADE_CORE_MUPEN64PLUS_NEXT 1
#define NIGHTSHADE_CORE_MELONDSDS 1
#define NIGHTSHADE_CORE_MGBA 1
#define NIGHTSHADE_CORE_FCEUMM 1
#define NIGHTSHADE_CORE_BSNES 1
#define NIGHTSHADE_CORE_MESEN 1
#define NIGHTSHADE_CORE_MESENS 1
#define NIGHTSHADE_CORE_SWANSTATION 1
#define NIGHTSHADE_CORE_GEARSYSTEM 1
#define NIGHTSHADE_CORE_MEDNAFEN_PCE 1
#define NIGHTSHADE_CORE_GW 1
#define NIGHTSHADE_CORE_BLASTEM 1
#define NIGHTSHADE_CORE_GEOLITH 1
#define NIGHTSHADE_CORE_MEDNAFEN_SATURN 1
#define NIGHTSHADE_CORE_FLYCAST 1
#define NIGHTSHADE_CORE_MEDNAFEN_VB 1
#define NIGHTSHADE_CORE_POKEMINI 1
#include "catalog.h"
#include "config.h"
#include "homebrew_ps2.h"
#include "homebrew_vita.h"
#include "homebrew_vita_folder.h"
#include "native_firmware.h"
#include "native_session.h"
#include "vita_catalog_fixture.h"
#include "optical_disc.h"
#include "probe_cache.h"
#include <algorithm>
#include <cassert>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <set>
#include <sstream>
#include <sys/stat.h>
#include <thread>

namespace fs = std::filesystem;
using namespace Nightshade::Systems;
// Enum values and picker order are pinned: a reorder or insertion fails to compile.
constexpr System kSystemOrder[]{System::switch1, System::switch2, System::wiiu, System::n3ds, System::nds,
    System::gamecube, System::wii, System::nes, System::fds, System::vs, System::snes, System::satellaview,
    System::n64, System::gb, System::gbc, System::gba, System::sgb, System::virtualboy, System::pokemini,
    System::gamewatch, System::ique, System::ps2, System::ps3, System::ps1, System::psp, System::genesis,
    System::mastersystem, System::gamegear, System::segacd, System::saturn, System::dreamcast,
    System::pcengine, System::neogeo, System::psvita};
constexpr Engine kEngineOrder[]{Engine::eden, Engine::cemu, Engine::azahar, Engine::melonds, Engine::dolphin,
    Engine::libretro, Engine::pcsx2, Engine::rpcs3, Engine::vita3k, Engine::ares};
template <typename T, std::size_t N> constexpr bool Sequential(const T (&values)[N]) {
    for (std::size_t i = 0; i < N; ++i) if (static_cast<std::size_t>(values[i]) != i) return false;
    return true;
}
constexpr bool CatalogOrder() {
    for (std::size_t i = 0; i < kSystems.size(); ++i) if (kSystems[i].system != kSystemOrder[i]) return false;
    return true;
}
static_assert(Sequential(kSystemOrder) && Sequential(kEngineOrder));
static_assert(std::size(kSystemOrder) == kSystems.size() && CatalogOrder());
static void Put(const fs::path& path, const std::string& contents = "test fixture") {
    fs::create_directories(path.parent_path());
    std::ofstream output(path, std::ios::binary);
    output << contents;
    assert(output.good());
}
// Every entry and its bytes, to prove a scan leaves a game folder untouched.
static std::map<std::string, std::string> Tree(const fs::path& root) {
    std::map<std::string, std::string> result;
    for (const auto& entry : fs::recursive_directory_iterator(root)) {
        std::ostringstream bytes;
        if (entry.is_regular_file()) bytes << std::ifstream(entry.path(), std::ios::binary).rdbuf();
        result[fs::relative(entry.path(), root).generic_string()] = (entry.is_directory() ? "dir:" : "file:") + bytes.str();
    }
    return result;
}
// Planned systems are listed with an honest status and refused at launch. The library's
// reason comes from EdenServices::system_settings_problem: a resolvable game whose engine
// NativeCoreIncluded rejects gets "<short name> engine is not included ...".
static void PlannedSystems(const fs::path& base) {
    const auto& ique = Describe(System::ique);
    assert(ique.id == "ique" && ique.engine == Engine::ares && ique.core == "ares-ique");
    assert(ique.status == Status::planned && !NativeCoreIncluded(System::ique));
    const auto& n64 = Describe(System::n64);
    assert(n64.engine == Engine::libretro && n64.core == "mupen64plus_next" && NativeCoreIncluded(System::n64));
    const auto& ps2 = Describe(System::ps2);
    assert(ps2.system == System::ps2 && ps2.id == "ps2" && ps2.name == "PlayStation 2" && ps2.short_name == "PS2");
    assert(ps2.engine == Engine::pcsx2 && ps2.core == "pcsx2" && ps2.status == Status::planned);
    const auto& ps3 = Describe(System::ps3);
    assert(ps3.system == System::ps3 && ps3.id == "ps3" && ps3.name == "PlayStation 3" && ps3.short_name == "PS3");
    assert(ps3.engine == Engine::rpcs3 && ps3.core == "rpcs3" && ps3.status == Status::planned);
    for (const auto& d : kSystems) {
        assert((d.engine == Engine::pcsx2) == (d.system == System::ps2));
        assert((d.engine == Engine::rpcs3) == (d.system == System::ps3));
        assert((d.engine == Engine::vita3k) == (d.system == System::psvita));
        assert((d.engine == Engine::ares) == (d.system == System::ique));
    }
    // Existing systems keep their IDs and picker positions (the launcher walkthrough selects
    // Game Boy by position); the planned systems are appended.
    const std::vector<std::string_view> existing{"switch", "switch2", "wiiu", "3ds", "ds", "gamecube", "wii", "nes",
        "fds", "vs", "snes", "satellaview", "n64", "gb", "gbc", "gba", "sgb", "virtualboy", "pokemini", "gamewatch", "ique"};
    for (std::size_t i = 0; i < existing.size(); ++i) assert(kSystems[i].id == existing[i]);
    assert(kSystems[21].system == System::ps2 && kSystems[22].system == System::ps3);
    // Even with every engine compiled in, only the integrated systems can start.
    const std::set<System> runnable{System::n64, System::nds, System::gb, System::gbc, System::gba, System::sgb,
                                    System::nes, System::fds, System::snes, System::vs, System::satellaview,
                                    System::virtualboy, System::pokemini, System::ps1, System::mastersystem,
                                    System::gamegear, System::pcengine, System::gamewatch, System::genesis, System::segacd,
                                    System::neogeo, System::saturn, System::dreamcast};
    for (const auto& d : kSystems) {
        assert(NativeCoreIncluded(d.system) == runnable.contains(d.system));
        if (runnable.contains(d.system)) assert(d.status == Status::development);
    }
    assert(NativeSetupProblem(System::ps2, base.string()).empty() && NativeSetupProblem(System::ps3, base.string()).empty());

    // Each PCSX2 disc format is recognized in its typed root. These expectations cover the
    // original 23 systems. More systems have their own disc and cartridge formats below.
    const std::vector<std::string> formats{"iso", "chd", "cso", "zso", "gz", "bin", "img", "mdf", "nrg"};
    for (const auto& extension : formats) {
        for (std::size_t index = 0; index <= static_cast<std::size_t>(System::ps3); ++index) {
            const auto& d = kSystems[index];
            const bool expected = d.system == System::ps2 ||
                (extension == "iso" && (d.system == System::gamecube || d.system == System::wii || d.system == System::ps3));
            assert(Accepts(d.system, "Game." + extension) == expected);
        }
        std::string upper = extension;
        for (char& c : upper) c -= 'a' - 'A';
        assert(Accepts(System::ps2, "GAME." + upper));
    }
    // Single-file images only: a .cue or .mds companion is not a second game.
    for (const char* companion : {"Game.cue", "Game.mds", "Game.ccd", "Game.sub", "Game.m3u", "Game.iso.part"})
        assert(!Accepts(System::ps2, companion));
    assert(Accepts(System::ps3, "Game.iso") && Accepts(System::ps3, "Homebrew.ELF"));
    for (const char* part : {"PARAM.SFO", "EBOOT.BIN", "PS3_DISC.SFB", "Game.bin", "Game.chd", "Game.pkg"})
        assert(!Accepts(System::ps3, part));

    const fs::path sony = base / "sony";
    for (const char* folder : {"ps2", "gamecube", "nes"}) {
        for (const auto& extension : formats) Put(sony / folder / ("Title " + extension + "." + extension));
        Put(sony / folder / "Title bin.cue", "FILE \"Title bin.bin\" BINARY\n  TRACK 01 MODE2/2352\n    INDEX 01 00:00:00\n");
        Put(sony / folder / "Title mdf.mds");
    }
    const std::vector<Root> discs{{System::ps2, "usb", (sony / "ps2").string()},
                                  {System::gamecube, "usb", (sony / "gamecube").string()},
                                  {System::nes, "usb", (sony / "nes").string()}};
    const auto disc_scan = Scan(discs);
    assert(disc_scan.issues.empty() && disc_scan.games.size() == formats.size() + 1);
    std::set<std::string> found;
    for (const auto& game : disc_scan.games) {
        assert(game.system != System::nes); // a foreign root never lists a PS2 image
        if (game.system == System::gamecube) { assert(game.format == "ISO" && game.name == "Title iso"); continue; }
        assert(game.system == System::ps2 && !game.folder && game.bytes == 12);
        found.insert(game.format);
        const auto resolved = Resolve(game.key, discs);
        assert(resolved && resolved->path == game.path && resolved->system == System::ps2);
        assert(!NativeCoreIncluded(resolved->system));
        assert(std::string(Describe(resolved->system).short_name) + " engine is not included in this development build yet." ==
               "PS2 engine is not included in this development build yet.");
    }
    assert((found == std::set<std::string>{"ISO", "CHD", "CSO", "ZSO", "GZ", "BIN", "IMG", "MDF", "NRG"}));

    // PS3: a disc image, a disc-layout folder, an installed-layout folder and authored PPU homebrew.
    const fs::path ps3_root = sony / "ps3";
    Put(ps3_root / "Disc Game/PS3_DISC.SFB");
    Put(ps3_root / "Disc Game/PS3_GAME/PARAM.SFO");
    Put(ps3_root / "Disc Game/PS3_GAME/ICON0.PNG");
    Put(ps3_root / "Disc Game/PS3_GAME/USRDIR/EBOOT.BIN");
    Put(ps3_root / "Disc Game/PS3_GAME/USRDIR/movies/intro.iso"); // inside a game: never a game itself
    Put(ps3_root / "BLUS00000/PARAM.SFO");
    Put(ps3_root / "BLUS00000/ICON0.PNG");
    Put(ps3_root / "BLUS00000/USRDIR/EBOOT.BIN");
    Put(ps3_root / "BLUS00000/cover.png");
    Put(ps3_root / "Image.iso");
    std::string ppu(0x200, '\0');
    ppu.replace(0, 7, "\x7f" "ELF\x02\x02\x01", 7);
    const auto set = [](std::string& file, std::size_t at, std::uint64_t value, unsigned bytes = 4) {
        while (bytes) { file.at(at + --bytes) = static_cast<char>(value & 0xff); value >>= 8; }
    };
    set(ppu, 16, 2, 2);
    set(ppu, 18, 21, 2);
    set(ppu, 20, 1);
    set(ppu, 24, 0x10100, 8);
    set(ppu, 32, 64, 8);
    set(ppu, 52, 64, 2);
    set(ppu, 54, 56, 2);
    set(ppu, 56, 2, 2);
    set(ppu, 64, 1);
    set(ppu, 68, 5);
    set(ppu, 80, 0x10000, 8);
    set(ppu, 96, ppu.size(), 8);
    set(ppu, 104, ppu.size(), 8);
    set(ppu, 120, 0x60000001);
    set(ppu, 128, 0x180, 8);
    set(ppu, 152, 32, 8);
    set(ppu, 160, 32, 8);
    set(ppu, 0x100, 0x10140);
    set(ppu, 0x180, 32);
    set(ppu, 0x184, 0x13bcc5f6);
    Put(ps3_root / "Original.ELF", ppu);
    Put(ps3_root / "Truncated.elf", ppu.substr(0, 0x184));
    auto invalid = ppu;
    set(invalid, 0x184, 0);
    Put(ps3_root / "Foreign.elf", invalid);
    set(invalid, 0x184, 0x13bcc5f6);
    set(invalid, 0x100, 0x20140);
    Put(ps3_root / "Bad Entry.elf", invalid);
    fs::create_symlink(ps3_root / "Original.ELF", ps3_root / "Linked.elf");
    // Not games: a stray PARAM.SFO, an installed layout without its EBOOT.BIN, an EBOOT.BIN
    // without PARAM.SFO, and a PS3_GAME folder without PARAM.SFO.
    Put(ps3_root / "Stray/PARAM.SFO");
    Put(ps3_root / "Partial/PARAM.SFO");
    fs::create_directories(ps3_root / "Partial/USRDIR");
    Put(ps3_root / "NoSfo/USRDIR/EBOOT.BIN");
    Put(ps3_root / "EmptyDisc/PS3_GAME/USRDIR/EBOOT.BIN");
    Put(ps3_root / "Misplaced/PS3_GAME");                     // a file, not the disc folder
    Put(ps3_root / "Misplaced/PARAM.SFO");
    // Links are never followed: a linked PS3_GAME folder or PARAM.SFO does not make a game.
    const fs::path elsewhere = sony / "outside-ps3";
    Put(elsewhere / "PS3_GAME/PARAM.SFO");
    Put(elsewhere / "PS3_GAME/USRDIR/EBOOT.BIN");
    Put(elsewhere / "PARAM.SFO");
    fs::create_directories(ps3_root / "LinkedDisc");
    fs::create_directory_symlink(elsewhere / "PS3_GAME", ps3_root / "LinkedDisc/PS3_GAME");
    Put(ps3_root / "LinkedSfo/USRDIR/EBOOT.BIN");
    fs::create_symlink(elsewhere / "PARAM.SFO", ps3_root / "LinkedSfo/PARAM.SFO");
    Put(ps3_root / "LinkedDiscSfo/PS3_GAME/USRDIR/EBOOT.BIN");
    fs::create_symlink(elsewhere / "PARAM.SFO", ps3_root / "LinkedDiscSfo/PS3_GAME/PARAM.SFO");
    const auto before = Tree(ps3_root);
    const std::vector<Root> ps3_roots{{System::ps3, "internal", ps3_root.string()}};
    const auto ps3_scan = Scan(ps3_roots);
    assert(ps3_scan.issues.empty() && ps3_scan.games.size() == 4);
    assert(Tree(ps3_root) == before);
    std::map<std::string, const Game*> by_name;
    for (const auto& game : ps3_scan.games) {
        assert(game.system == System::ps3 && by_name.emplace(game.name, &game).second);
        const auto resolved = Resolve(game.key, ps3_roots);
        assert(resolved && resolved->path == game.path && resolved->folder == game.folder);
        const auto identity = ParseKey(game.key);
        assert(identity && identity->system == System::ps3 && Key(*identity) == game.key);
        assert(!NativeCoreIncluded(resolved->system));
        assert(std::string(Describe(resolved->system).short_name) + " engine is not included in this development build yet." ==
               "PS3 engine is not included in this development build yet.");
    }
    assert(by_name.count("Disc Game") && by_name["Disc Game"]->folder && by_name["Disc Game"]->format == "Folder");
    assert(by_name.count("BLUS00000") && by_name["BLUS00000"]->folder && by_name["BLUS00000"]->cover == (fs::canonical(ps3_root) / "BLUS00000/cover.png").string());
    assert(by_name.count("Image") && !by_name["Image"]->folder && by_name["Image"]->format == "ISO");
    assert(by_name.count("Original") && !by_name["Original"]->folder && by_name["Original"]->format == "ELF");
    for (const char* stray : {"Stray", "Partial", "NoSfo", "EmptyDisc", "Misplaced", "LinkedDisc", "LinkedSfo",
                              "LinkedDiscSfo", "LinkedDiscSfo/PS3_GAME", "Truncated.elf", "Foreign.elf",
                              "Bad Entry.elf", "Linked.elf"})
        assert(!Resolve(Key({System::ps3, "internal", stray}), ps3_roots));
    // A disc dump's own PS3_GAME folder is not a second, installed-layout identity, and a root
    // pointed at the disc folder itself lists nothing from inside it.
    assert(!Resolve(Key({System::ps3, "internal", "Disc Game/PS3_GAME"}), ps3_roots));
    const std::vector<Root> disc_root{{System::ps3, "disc", (ps3_root / "Disc Game").string()}};
    assert(!Resolve(Key({System::ps3, "disc", "PS3_GAME"}), disc_root));
    const auto disc_only = Scan(disc_root);
    assert(disc_only.issues.empty() && disc_only.games.empty());
    // The same folders under a PS2 root are never PS2 folder games; folder detection is per system.
    const std::vector<Root> foreign{{System::ps2, "usb", ps3_root.string()}};
    const auto foreign_scan = Scan(foreign);
    assert(std::none_of(foreign_scan.games.begin(), foreign_scan.games.end(), [](const Game& g) { return g.folder; }));

    // An unlisted PS3 folder with PARAM.SFO (DLC, game data) is not walked, so it cannot use up the
    // scan budget shared with every other root or list a file from inside it.
    const fs::path budget = base / "budget";
    Put(budget / "ps3/DLC Pack/PARAM.SFO");
    Put(budget / "ps3/DLC Pack/bonus.iso");
    for (int i = 0; i < 300; ++i) Put(budget / "ps3/DLC Pack" / ("data" + std::to_string(i) + ".edat"));
    Put(budget / "nes/Game.nes");
    ScanOptions small;
    small.max_entries = 200;
    const auto budgeted = Scan({{System::ps3, "internal", (budget / "ps3").string()},
                                {System::nes, "usb", (budget / "nes").string()}}, small);
    assert(budgeted.issues.empty() && budgeted.games.size() == 1 && budgeted.games[0].system == System::nes);

    // PS3 folder names match exactly, as for Wii U and Switch 2. Only a case-sensitive volume can show it.
    Put(base / "case/probe");
    if (!fs::exists(base / "case/PROBE")) {
        const fs::path cased = base / "case/ps3";
        Put(cased / "lower disc/ps3_game/param.sfo");
        Put(cased / "lower disc/ps3_game/usrdir/eboot.bin");
        Put(cased / "lower installed/param.sfo");
        Put(cased / "lower installed/usrdir/eboot.bin");
        Put(cased / "Upper/PARAM.SFO");
        Put(cased / "Upper/USRDIR/EBOOT.BIN");
        const auto cased_scan = Scan({{System::ps3, "internal", cased.string()}});
        assert(cased_scan.issues.empty() && cased_scan.games.size() == 1 && cased_scan.games[0].name == "Upper");
        std::cout << "checked: PS3 folder names are case-sensitive on a case-sensitive volume\n";
    } else {
        std::cout << "SKIP: PS3 folder-name case check (temporary folder is on a case-insensitive volume)\n";
    }

    const auto configured = ParseConfiguration(R"({"version":1,"roots":[{"system":"ps3","id":"usb","path":"/mnt/usb0/PS3"}]})", base.string());
    assert(configured.error.empty() && configured.roots.size() == 33);
    assert(std::count_if(configured.roots.begin(), configured.roots.end(), [](const auto& r) { return r.system == System::ps3 && r.id == "usb"; }) == 1);
    assert(std::count_if(configured.roots.begin(), configured.roots.end(), [](const auto& r) { return r.system == System::ps2 && r.id == "default"; }) == 1);
}
// Create original one- or two-block discs with stored or zlib-compressed headers.
static std::string Gcz(const std::string& disc_header, unsigned blocks, bool compress_first = false) {
    constexpr std::size_t block_size = 0x4000;
    const auto data_offset = 32 + blocks * 12;
    std::string gcz(data_offset, '\0');
    const auto store = [&](std::size_t at, std::uint64_t value, unsigned size) {
        for (unsigned i = 0; i < size; ++i) gcz[at + i] = static_cast<char>(value >> (8 * i));
    };
    store(0, 0xb10bc001, 4);
    store(16, blocks * block_size, 8);
    store(24, block_size, 4);
    store(28, blocks, 4);
    for (unsigned block = 0; block < blocks; ++block) {
        std::string payload(block_size, '\0');
        if (!block) payload.replace(0, disc_header.size(), disc_header);
        const bool compress_block = !block && compress_first;
        if (compress_block) {
            std::string encoded(mz_compressBound(payload.size()), '\0');
            mz_ulong size = encoded.size();
            assert(mz_compress(reinterpret_cast<unsigned char*>(encoded.data()), &size,
                               reinterpret_cast<const unsigned char*>(payload.data()), payload.size()) == MZ_OK);
            assert(size < block_size);
            encoded.resize(size);
            payload = std::move(encoded);
        }
        const auto offset = gcz.size() - data_offset;
        store(32 + block * 8, offset | (compress_block ? 0 : std::uint64_t{1} << 63), 8);
        const auto adler = mz_adler32(MZ_ADLER32_INIT, reinterpret_cast<const unsigned char*>(payload.data()), payload.size());
        store(32 + blocks * 8 + block * 4, adler, 4);
        gcz += payload;
    }
    store(8, gcz.size() - data_offset, 8);
    return gcz;
}

static std::string FirstSlotWbfs(const std::string& disc_header) {
    constexpr std::size_t hd_sector = 0x200, wbfs_sector = 0x100000;
    std::string wbfs(wbfs_sector * 2, '\0');
    wbfs.replace(0, 4, "WBFS");
    wbfs[6] = 0x10; // File size in 512-byte sectors, big endian (0x1000).
    wbfs[8] = 9;
    wbfs[9] = 20;
    wbfs[12] = 1;
    wbfs.replace(hd_sector, disc_header.size(), disc_header);
    wbfs[hd_sector + 0x101] = 1; // Logical block zero is at physical WBFS sector 1.
    wbfs.replace(wbfs_sector, disc_header.size(), disc_header);
    return wbfs;
}

static std::string HomebrewMetadata(std::u16string_view english, std::u16string_view japanese = {},
                                    std::u16string_view last_language = {}) {
    constexpr std::size_t smdh = 0x3c;
    std::string fixture(smdh + 0x36c0, '\0');
    fixture.replace(0, 4, "3DSX");
    fixture[4] = 0x2c;
    fixture[6] = 8;
    fixture[0x20] = smdh;
    fixture[0x24] = static_cast<char>(0xc0);
    fixture[0x25] = 0x36;
    fixture.replace(smdh, 4, "SMDH");
    const auto write_title = [&](std::size_t offset, std::u16string_view title) {
        assert(title.size() <= 0x40);
        for (char16_t unit : title) {
            fixture[offset++] = static_cast<char>(unit);
            fixture[offset++] = static_cast<char>(unit >> 8);
        }
    };
    write_title(smdh + 8, japanese);
    write_title(smdh + 8 + 0x200, english);
    write_title(smdh + 8 + 11 * 0x200, last_language);
    return fixture;
}

void CheckHomebrew3dsExecutable(const std::filesystem::path& path);

static void ThreeDsHomebrewTitles(const fs::path& base) {
    const auto folder = base / "3ds-homebrew";
    const std::vector<Root> roots{{System::n3ds, "usb", folder.string()}};
    const auto fixture = HomebrewMetadata(u"Lunar\nGarden \U0001f319  ", u"別名");
    Put(folder / "Archive.3DSX", fixture);
    Put(folder / "Archive.png");
    Put(folder / "Fallback Language.3dsx", HomebrewMetadata({}, u"月の庭"));
    Put(folder / "Blank.3dsx", HomebrewMetadata(u" \t\r\n"));
    Put(folder / "Invalid Text.3dsx", HomebrewMetadata(std::u16string(1, 0xd800)));
    Put(folder / "Invalid English.3dsx", HomebrewMetadata(std::u16string(1, 0xdc00), u"星"));
    std::u16string edge_name(64, u'L');
    Put(folder / "Last Language.3dsx", HomebrewMetadata({}, {}, edge_name));
    edge_name.back() = 0xd800;
    Put(folder / "Trailing Surrogate.3dsx", HomebrewMetadata({}, {}, edge_name));
    Put(folder / "Absent.3dsx", fixture.substr(0, 0x20));
    Put(folder / "Truncated.3dsx", fixture.substr(0, fixture.size() - 1));
    auto wrong_magic = fixture;
    wrong_magic[0x3c] = 'X';
    Put(folder / "Wrong Magic.3dsx", wrong_magic);
    auto overlap = fixture;
    overlap[0x20] = 0;
    Put(folder / "Overlap.3dsx", overlap);
    auto out_of_range = fixture;
    out_of_range[0x23] = static_cast<char>(0xff);
    Put(folder / "Outside.3dsx", out_of_range);
    Put(folder / "Other Cart.3ds", fixture);
    Put(folder / "Compressed.3dsx", "Z3DS");
    Put(folder / "Compressed.z3dsx", fixture);
    fs::create_symlink(folder / "Archive.3DSX", folder / "Linked.3dsx");

    const auto before = Tree(folder);
    ProbeCache cache;
    const auto scan = Scan(roots, {}, &cache);
    const std::map<std::string, std::string> expected{
        {"Archive.3DSX", "Lunar Garden \xf0\x9f\x8c\x99"},
        {"Fallback Language.3dsx", "月の庭"}, {"Blank.3dsx", "Blank"},
        {"Invalid Text.3dsx", "Invalid Text"}, {"Invalid English.3dsx", "星"},
        {"Last Language.3dsx", std::string(64, 'L')},
        {"Trailing Surrogate.3dsx", "Trailing Surrogate"}, {"Absent.3dsx", "Absent"}, {"Truncated.3dsx", "Truncated"},
        {"Wrong Magic.3dsx", "Wrong Magic"}, {"Overlap.3dsx", "Overlap"},
        {"Outside.3dsx", "Outside"}, {"Other Cart.3ds", "Other Cart"},
        {"Compressed.3dsx", "Compressed"}, {"Compressed.z3dsx", "Compressed"},
    };
    assert(scan.issues.empty() && scan.games.size() == expected.size());
    for (const auto& game : scan.games) {
        const auto filename = fs::path(game.path).filename().string();
        assert(expected.at(filename) == game.name);
        assert(game.key == Key({System::n3ds, "usb", filename}));
        const auto resolved = Resolve(game.key, roots);
        assert(resolved && resolved->name == game.name && resolved->path == game.path);
    }
    assert(!Resolve(Key({System::n3ds, "usb", "Linked.3dsx"}), roots));
    assert(Tree(folder) == before);
    const auto key = Key({System::n3ds, "usb", "Archive.3DSX"});
    const auto original = Resolve(key, roots);
    assert(original && original->format == "3DSX" && original->bytes == fixture.size());
    assert(original->cover == fs::canonical(folder / "Archive.png").string());
    Put(folder / "Archive.3DSX", HomebrewMetadata(u"Sunlit Garden"));
    const auto updated = Scan(roots, {}, &cache);
    assert(updated.issues.empty() && updated.games.size() == expected.size());
    const auto renamed = std::find_if(updated.games.begin(), updated.games.end(), [&](const auto& game) {
        return game.key == key;
    });
    assert(renamed != updated.games.end() && renamed->name == "Sunlit Garden");
    assert(renamed->path == original->path && renamed->cover == original->cover);
}

// An original WUHB listing fixture with a header-shaped program and a menu name.
// No executable instructions, game data or copyrighted assets enter this bundle.
static std::string WiiUBundle(std::string_view metadata) {
    constexpr std::size_t partition = 0x200, program_size = 32;
    const auto directory_hash = (partition + program_size + metadata.size() + 3) & ~std::size_t{3};
    const auto directory_table = directory_hash + 4;
    const auto file_hash = directory_table + 80;
    const auto file_table = file_hash + 4;
    std::string bytes(file_table + 80, '\0');
    const auto write = [&](std::size_t at, std::uint64_t value, unsigned count = 4) {
        for (unsigned i = 0; i < count; ++i) bytes[at + i] = static_cast<char>(value >> (8 * (count - 1 - i)));
    };
    bytes.replace(0, 4, "WUHB");
    write(4, 80);
    write(8, directory_hash, 8); write(16, 4, 8);
    write(24, directory_table, 8); write(32, 80, 8);
    write(40, file_hash, 8); write(48, 4, 8);
    write(56, file_table, 8); write(64, 80, 8);
    write(72, partition, 8);
    bytes.replace(partition, 9, "\x7f" "ELF\x01\x02\x01\xca\xfe");
    bytes.replace(partition + program_size, metadata.size(), metadata);
    constexpr auto none = 0xffffffffu;
    const auto directory = [&](unsigned at, unsigned sibling, unsigned child, unsigned file, std::string_view name) {
        const auto record = directory_table + at;
        write(record + 4, sibling); write(record + 8, child); write(record + 12, file);
        write(record + 16, none); write(record + 20, name.size());
        bytes.replace(record + 24, name.size(), name);
    };
    directory(0, none, 24, none, "");
    directory(24, 52, none, 0, "code");
    directory(52, none, none, 40, "meta");
    const auto entry = [&](unsigned at, unsigned parent, std::size_t offset, std::size_t size, std::string_view name) {
        const auto record = file_table + at;
        write(record, parent); write(record + 4, none);
        write(record + 8, offset, 8); write(record + 16, size, 8);
        write(record + 24, none); write(record + 28, name.size());
        bytes.replace(record + 32, name.size(), name);
    };
    entry(0, 24, 0, program_size, "root.rpx");
    entry(40, 52, program_size, metadata.size(), "meta.ini");
    return bytes;
}

static void WiiUHomebrewTitles(const fs::path& base) {
    const auto folder = base / "wiiu-homebrew";
    const auto original = WiiUBundle("[ignored]\nshortname=Ignore me\n[menu]\r\nlongname=Frostfall Studio\r\nshortname=Frostfall\r\n");
    Put(folder / "original.WUHB", original);
    Put(folder / "fallback.wuhb", WiiUBundle("[menu]\nshortname=\xff\n"));
    Put(folder / "long.wuhb", WiiUBundle("[menu]\nlongname=Frostfall Studio\n"));
    Put(folder / "truncated.wuhb", original.substr(0, original.size() - 1));
    auto invalid = original;
    invalid[0x200] = 0;
    Put(folder / "program.wuhb", invalid);
    invalid = original;
    invalid.replace(24, 8, 8, '\xff');
    Put(folder / "range.wuhb", invalid);
    assert(Describe(System::wiiu).status == Status::planned);
    const std::vector<Root> roots{{System::wiiu, "homebrew", folder.string()}};
    const auto scan = Scan(roots);
    assert(scan.issues.empty() && scan.games.size() == 3);
    const auto named = Resolve(Key({System::wiiu, "homebrew", "original.WUHB"}), roots);
    assert(named && named->format == "WUHB" && named->name == "Frostfall" && named->bytes == original.size());
    assert(Resolve(Key({System::wiiu, "homebrew", "fallback.wuhb"}), roots)->name == "fallback");
    assert(Resolve(Key({System::wiiu, "homebrew", "long.wuhb"}), roots)->name == "Frostfall Studio");
    assert(!Resolve(Key({System::wiiu, "homebrew", "program.wuhb"}), roots));
    assert(!Resolve(Key({System::wiiu, "homebrew", "range.wuhb"}), roots));
    std::cout << "PASS: Wii U homebrew container, bounded catalog title, UTF-8 fallback and malformed media rejection\n";
}

static void AdditionalCatalogFormats(const fs::path& base) {
    const auto optical = base / "optical";
    const std::vector<Root> discs{{System::gamecube, "usb", optical.string()},
                                  {System::wii, "usb", optical.string()}};
    std::string gc(32, '\0'), wii(32, '\0');
    gc.replace(0x1c, 4, "\xc2\x33\x9f\x3d", 4);
    wii.replace(0x18, 4, "\x5d\x1c\x9e\xa3", 4);
    Put(optical / "Cube.ISO", gc);
    Put(optical / "Wii.iso", wii);
    std::string dol(0x120, '\0');
    dol.replace(0, 4, "\x00\x00\x01\x00", 4);
    dol.replace(0x48, 4, "\x80\x00\x31\x00", 4);
    dol.replace(0x90, 4, "\x00\x00\x00\x20", 4);
    dol.replace(0xe0, 4, "\x80\x00\x31\x00", 4);
    Put(optical / "Homebrew.DOL", dol);
    auto wii_dol = dol;
    wii_dol.replace(0x100, 4, "\x7c\x13\xfb\xa6", 4);
    Put(optical / "Wii Homebrew.dol", wii_dol);
    Put(optical / "Truncated.dol", dol.substr(0, dol.size() - 1));
    auto overlapping_dol = dol;
    overlapping_dol.resize(0x140);
    overlapping_dol.replace(0x04, 4, "\x00\x00\x01\x04", 4);
    overlapping_dol.replace(0x4c, 4, "\x80\x00\x31\x04", 4);
    overlapping_dol.replace(0x94, 4, "\x00\x00\x00\x04", 4);
    Put(optical / "Overlapping.dol", overlapping_dol);
    std::string rvz(0x58, '\0');
    rvz.replace(0, 4, "RVZ\x01", 4);
    Put(optical / "Wii.rvz", rvz + wii);
    std::string wia = rvz;
    wia.replace(0, 3, "WIA");
    Put(optical / "Cube.WIA", wia + gc);
    std::string ciso(0x8000, '\0');
    ciso.replace(0, 4, "CISO");
    ciso[5] = 0x40;
    ciso[8] = 1;
    Put(optical / "Cube.ciso", ciso + gc);

    const auto gcz_cube = Gcz(gc, 1);
    const auto gcz_wii = Gcz(wii, 2);
    const auto compressed_cube = Gcz(gc, 2, true);
    const auto compressed_wii = Gcz(wii, 1, true);
    const auto wbfs_wii = FirstSlotWbfs(wii);
    Put(optical / "Cube.GCZ", gcz_cube);
    Put(optical / "Wii.gcz", gcz_wii);
    Put(optical / "Compressed Cube.gcz", compressed_cube);
    Put(optical / "Compressed Wii.gcz", compressed_wii);
    Put(optical / "Wii.WBFS", wbfs_wii);
    assert(ProbeOpticalDisc(optical / "Cube.GCZ") == OpticalDisc::gamecube);
    assert(ProbeOpticalDisc(optical / "Wii.gcz") == OpticalDisc::wii);
    assert(ProbeOpticalDisc(optical / "Compressed Cube.gcz") == OpticalDisc::gamecube);
    assert(ProbeOpticalDisc(optical / "Compressed Wii.gcz") == OpticalDisc::wii);
    assert(ProbeOpticalDisc(optical / "Wii.WBFS") == OpticalDisc::wii);

    auto unsupported_gcz = gcz_wii;
    unsupported_gcz[39] = 0; // The compressed flag requires a valid zlib stream.
    Put(optical / "Unprobed.gcz", unsupported_gcz);
    const auto malformed = base / "optical-malformed";
    auto gcz_outside_payload = gcz_wii;
    gcz_outside_payload[10] = 1;
    Put(malformed / "Outside.gcz", gcz_outside_payload);
    Put(malformed / "Short.gcz", gcz_cube.substr(0, gcz_cube.size() - 1));
    auto gcz_bad_checksum = compressed_wii;
    gcz_bad_checksum[40] ^= 1;
    Put(malformed / "Checksum.gcz", gcz_bad_checksum);
    auto gcz_wrong_block_size = compressed_wii;
    gcz_wrong_block_size[25] = static_cast<char>(0x80);
    Put(malformed / "Block size.gcz", gcz_wrong_block_size);
    auto gcz_oversize_probe = compressed_wii;
    gcz_oversize_probe[26] = static_cast<char>(0x40);
    Put(malformed / "Oversize discovery.gcz", gcz_oversize_probe);
    auto wbfs_hole = wbfs_wii;
    wbfs_hole[0x301] = 0;
    Put(malformed / "Hole.wbfs", wbfs_hole);
    auto wbfs_empty = wbfs_wii;
    wbfs_empty[12] = 0;
    Put(malformed / "Empty.wbfs", wbfs_empty);
    auto wbfs_bad_shift = wbfs_wii;
    wbfs_bad_shift[9] = static_cast<char>(255);
    Put(malformed / "Shift.wbfs", wbfs_bad_shift);
    Put(malformed / "Split.wbfs", wbfs_wii.substr(0, wbfs_wii.size() / 2));
    for (const auto& entry : fs::directory_iterator(malformed))
        assert(ProbeOpticalDisc(entry.path()) == OpticalDisc::unknown);
    assert(ProbeOpticalDisc(optical / "Unprobed.gcz") == OpticalDisc::unknown);

    auto scanned = Scan(discs);
    using RoutedDisc = std::pair<System, std::string>;
    const std::set<RoutedDisc> expected{{System::gamecube, "Cube.ISO"}, {System::gamecube, "Cube.WIA"},
        {System::gamecube, "Cube.ciso"}, {System::gamecube, "Cube.GCZ"}, {System::gamecube, "Compressed Cube.gcz"},
        {System::gamecube, "Unprobed.gcz"}, {System::gamecube, "Homebrew.DOL"},
        {System::wii, "Wii.iso"}, {System::wii, "Wii.rvz"}, {System::wii, "Wii.gcz"},
        {System::wii, "Compressed Wii.gcz"}, {System::wii, "Wii.WBFS"}, {System::wii, "Unprobed.gcz"},
        {System::wii, "Wii Homebrew.dol"}};
    std::set<RoutedDisc> actual;
    assert(scanned.issues.empty() && scanned.games.size() == expected.size());
    for (const auto& game : scanned.games) {
        actual.emplace(game.system, fs::path(game.path).filename().string());
        assert(Resolve(game.key, discs));
    }
    assert(actual == expected);
    assert(Resolve(Key({System::gamecube, "usb", "Homebrew.DOL"}), discs)->format == "DOL");
    assert(Resolve(Key({System::wii, "usb", "Wii Homebrew.dol"}), discs)->format == "DOL");
    assert(!Resolve(Key({System::wii, "usb", "Homebrew.DOL"}), discs));
    assert(!Resolve(Key({System::gamecube, "usb", "Wii Homebrew.dol"}), discs));
    assert(!Resolve(Key({System::gamecube, "usb", "Truncated.dol"}), discs));
    assert(!Resolve(Key({System::gamecube, "usb", "Overlapping.dol"}), discs));
    assert(!Resolve(Key({System::wii, "usb", "Cube.ISO"}), discs));
    assert(!Resolve(Key({System::gamecube, "usb", "Wii.rvz"}), discs));
    assert(!Resolve(Key({System::wii, "usb", "Cube.GCZ"}), discs));
    assert(!Resolve(Key({System::gamecube, "usb", "Wii.gcz"}), discs));
    assert(!Resolve(Key({System::gamecube, "usb", "Compressed Wii.gcz"}), discs));
    assert(!Resolve(Key({System::wii, "usb", "Compressed Cube.gcz"}), discs));

    const auto wiiu = base / "wiiu-casing";
    Put(wiiu / "Mixed/cOdE/game.rpx");
    Put(wiiu / "Mixed/Content/data.bin");
    Put(wiiu / "Mixed/META/META.XML");
    const std::vector<Root> wiiu_roots{{System::wiiu, "usb", wiiu.string()}};
    scanned = Scan(wiiu_roots);
    assert(scanned.issues.empty() && scanned.games.size() == 1 && scanned.games[0].folder);
    assert(Resolve(Key({System::wiiu, "usb", "Mixed"}), wiiu_roots)->folder);
    fs::create_directories(wiiu / "Linked");
    fs::create_directory_symlink(wiiu / "Mixed/cOdE", wiiu / "Linked/Code");
    Put(wiiu / "Linked/Content/data.bin");
    Put(wiiu / "Linked/Meta/meta.xml");
    assert(!Resolve(Key({System::wiiu, "usb", "Linked"}), wiiu_roots));

    const auto switch2 = base / "switch2-nup";
    Put(switch2 / "Game.NUP");
    Put(switch2 / "Update.nsp");
    Put(switch2 / "Game.nup.part");
    const std::vector<Root> nx2_roots{{System::switch2, "usb", switch2.string()}};
    scanned = Scan(nx2_roots);
    assert(scanned.issues.empty() && scanned.games.size() == 1 && scanned.games[0].format == "NUP");
    assert(Resolve(scanned.games[0].key, nx2_roots));
    assert(!NativeCoreIncluded(System::switch2));

    const auto roms = base / "frontend-collection";
    Put(roms / "ES-DE/gamelist.xml", "<gameList/>");
    Put(roms / "ES-DE/Keep.nes");
    Put(roms / "ES-DE/MaNuAls/Ignore.nes");
    Put(roms / "ES-DE/Downloaded_Media/Ignore.nes");
    Put(roms / "Personal/Images/Keep.nes");
    for (int i = 0; i < 50; ++i) Put(roms / "ES-DE/Videos" / (std::to_string(i) + ".mp4"));
    const std::vector<Root> rom_roots{{System::nes, "usb", roms.string()}};
    ScanOptions options;
    options.max_entries = 20;
    scanned = Scan(rom_roots, options);
    assert(scanned.issues.empty() && scanned.games.size() == 2);
    // A user who deliberately chooses a directory as their games root can still scan it.
    scanned = Scan({{System::nes, "explicit", (roms / "ES-DE/MaNuAls").string()}});
    assert(scanned.issues.empty() && scanned.games.size() == 1);
}

// Small ZIP fixture with stored bytes and matching directory entries.
static std::string StoredZip(std::initializer_list<std::string_view> members) {
    const auto put16 = [](std::string& bytes, std::size_t at, std::size_t value) {
        bytes[at] = static_cast<char>(value & 0xff);
        bytes[at + 1] = static_cast<char>((value >> 8) & 0xff);
    };
    const std::string crc("\x83\x16\xdc\x8c", 4); // one byte: x
    std::string files, directory;
    for (const auto member : members) {
        std::string local(30, '\0');
        local.replace(0, 4, "PK\x03\x04", 4);
        local[4] = 20;
        local.replace(14, 4, crc);
        local[18] = local[22] = 1;
        put16(local, 26, member.size());
        std::string entry(46, '\0');
        entry.replace(0, 4, "PK\x01\x02", 4);
        entry[4] = entry[6] = 20;
        entry.replace(16, 4, crc);
        entry[20] = entry[24] = 1;
        put16(entry, 28, member.size());
        put16(entry, 42, files.size());
        files += local;
        files += member;
        files += 'x';
        directory += entry;
        directory += member;
    }
    std::string end(22, '\0');
    end.replace(0, 4, "PK\x05\x06", 4);
    put16(end, 8, members.size());
    put16(end, 10, members.size());
    put16(end, 12, directory.size());
    put16(end, 16, files.size());
    return files + directory + end;
}

static void IncrementalProbes(const fs::path& base) {
    const auto fixture = base / "probe-cache";
    const auto discs = fixture / "discs";
    const auto cartridges = fixture / "cartridges";
    const auto disc = discs / "Disc.iso";
    const auto zip = cartridges / "Collection/Cart.zip";
    std::string wii(32, '\0'), gamecube(32, '\0');
    wii.replace(0x18, 4, "\x5d\x1c\x9e\xa3", 4);
    gamecube.replace(0x1c, 4, "\xc2\x33\x9f\x3d", 4);
    const auto mono = StoredZip({"Alpha.gb"});
    const auto color = StoredZip({"Beta.gbc"});
    assert(mono.size() == color.size());
    Put(disc, wii);
    Put(zip, mono);
    for (const auto& file : {disc, zip})
        fs::last_write_time(file, fs::last_write_time(file) - std::chrono::hours(1));

    const std::vector<Root> roots{{System::wii, "usb", discs.string()},
                                  {System::gamecube, "usb", discs.string()},
                                  {System::gb, "usb", cartridges.string()},
                                  {System::gbc, "usb", cartridges.string()}};
    const auto wii_key = Key({System::wii, "usb", "Disc.iso"});
    const auto cube_key = Key({System::gamecube, "usb", "Disc.iso"});
    const auto mono_key = Key({System::gb, "usb", "Collection/Cart.zip"});
    const auto color_key = Key({System::gbc, "usb", "Collection/Cart.zip"});
    const auto keys = [](const ScanResult& scan) {
        std::set<std::string> result;
        for (const auto& game : scan.games) result.insert(game.key);
        assert(result.size() == scan.games.size());
        return result;
    };
    const std::set<std::string> original{wii_key, mono_key};
    assert(keys(Scan(roots)) == original);
    const auto has_issue = [](const ScanResult& scan, Problem problem) {
        return std::any_of(scan.issues.begin(), scan.issues.end(), [problem](const Issue& issue) {
            return issue.problem == problem;
        });
    };

    ProbeCache cache;
    const auto full = [&] {
        const auto scan = Scan(roots, {}, &cache);
        assert(scan.issues.empty() && keys(scan) == original);
        return cache.stats();
    };
    auto stats = full();
    assert(stats.hits == 0 && stats.reads == 4);
    stats = full();
    assert(stats.hits == 4 && stats.reads == 0);

    // A partial or cancelled pass can use earlier hints. It cannot replace
    // the last complete set with an incomplete list of visited files.
    ScanOptions profile;
    profile.max_depth = 0;
    const auto shallow = Scan(roots, profile, &cache);
    assert(has_issue(shallow, Problem::limit) && keys(shallow) == std::set<std::string>{wii_key});
    profile = {};
    profile.max_entries = 1;
    const auto bounded = Scan(roots, profile, &cache);
    assert(has_issue(bounded, Problem::limit) && keys(bounded) == std::set<std::string>{wii_key});
    std::atomic<bool> stop{true};
    profile = {};
    profile.stop = &stop;
    const auto cancelled = Scan(roots, profile, &cache);
    assert(has_issue(cancelled, Problem::cancelled) && cancelled.games.empty());
    assert(cache.stats().hits == 0 && cache.stats().reads == 0);
    stats = full();
    assert(stats.hits == 4 && stats.reads == 0);

    const auto saved = fixture / "header-probes";
    assert(cache.save(saved.string()));
    ProbeCache reloaded;
    assert(reloaded.load(saved.string()));
    assert(keys(Scan(roots, {}, &reloaded)) == original);
    assert(reloaded.stats().hits == 4 && reloaded.stats().reads == 0);
    const auto contents = [](const fs::path& path) {
        std::ostringstream text;
        text << std::ifstream(path, std::ios::binary).rdbuf();
        return text.str();
    };
    const auto original_cache = contents(saved);
    assert(!original_cache.empty());
    auto old_cache = original_cache;
    old_cache.replace(0, old_cache.find('\n'), "nightshade-probes-1");
    const auto old_path = fixture / "previous-header-probes";
    Put(old_path, old_cache);
    ProbeCache stale;
    assert(!stale.load(old_path.string()));
    assert(keys(Scan(roots, {}, &stale)) == original);
    assert(stale.stats().hits == 0 && stale.stats().reads == 4);
    const auto alias = fixture / "linked-probes";
    fs::create_symlink(saved, alias);
    ProbeCache from_alias;
    assert(!from_alias.load(alias.string()));
    assert(cache.save(alias.string()));
    assert(fs::is_regular_file(fs::symlink_status(alias)) && contents(saved) == original_cache);
    assert(from_alias.load(alias.string()));
    assert(keys(Scan(roots, {}, &from_alias)) == original);
    assert(from_alias.stats().hits == 4 && from_alias.stats().reads == 0);
    auto truncated = original_cache;
    truncated.pop_back();
    Put(saved, truncated);
    assert(!reloaded.load(saved.string()));
    Put(saved, "invalid cache document");
    assert(!reloaded.load(saved.string()));
    (void)reloaded.load((fixture / "absent-cache").string());
    assert(keys(Scan(roots, {}, &reloaded)) == original);
    assert(reloaded.stats().hits == 4 && reloaded.stats().reads == 0);
    ProbeCache empty;
    assert(!empty.load(saved.string()));
    assert(keys(Scan(roots, {}, &empty)) == original);
    assert(empty.stats().hits == 0 && empty.stats().reads == 4);

    const auto rewrite = [](const fs::path& path, const std::string& bytes) {
        const auto modified = fs::last_write_time(path);
        struct stat before{}, after{};
        assert(::stat(path.c_str(), &before) == 0 && static_cast<std::uintmax_t>(before.st_size) == bytes.size());
        // Leave room for hosts that update change time on a clock tick while
        // holding the path, inode, size and modification time.
        std::this_thread::sleep_for(std::chrono::milliseconds(30));
        Put(path, bytes);
        fs::last_write_time(path, modified);
        assert(::stat(path.c_str(), &after) == 0 && before.st_dev == after.st_dev &&
               before.st_ino == after.st_ino && before.st_size == after.st_size &&
               fs::last_write_time(path) == modified);
    };

    rewrite(disc, gamecube);
    // Launch revalidates the file independently before even refreshing the cache.
    assert(!Resolve(wii_key, roots) && Resolve(cube_key, roots));
    profile = {};
    profile.max_entries = 1;
    const auto partial_rewrite = Scan(roots, profile, &reloaded);
    assert(has_issue(partial_rewrite, Problem::limit) && partial_rewrite.games.empty());
    assert(reloaded.stats().reads == 1);
    assert((keys(Scan(roots, {}, &reloaded)) == std::set<std::string>{cube_key, mono_key}));
    // The new Wii hint read during the limited scan was never published.
    assert(reloaded.stats().hits == 2 && reloaded.stats().reads == 2);

    rewrite(zip, color);
    assert(!Resolve(mono_key, roots) && Resolve(color_key, roots));
    assert((keys(Scan(roots, {}, &reloaded)) == std::set<std::string>{cube_key, color_key}));
    assert(reloaded.stats().hits == 2 && reloaded.stats().reads == 2);

    // Reusing the header does not skip ordinary mutable listing fields,
    // nor keep entries around after their files leave the drive.
    const auto cover = discs / "Disc.jpg";
    Put(cover);
    const auto with_cover = Scan(roots, {}, &reloaded);
    const auto covered = std::find_if(with_cover.games.begin(), with_cover.games.end(), [&](const Game& game) {
        return game.key == cube_key;
    });
    assert(covered != with_cover.games.end() && covered->cover == fs::canonical(cover).string());
    assert(reloaded.stats().hits == 4 && reloaded.stats().reads == 0);
    assert(fs::remove(zip));
    assert(keys(Scan(roots, {}, &reloaded)) == std::set<std::string>{cube_key});
    assert(reloaded.stats().hits == 2 && reloaded.stats().reads == 0 && !Resolve(color_key, roots));

    // A moved root keeps its game key. A different canonical path gets a
    // fresh header probe even if a drive move preserved the file inode.
    auto moved = roots;
    const auto destination = fixture / "moved-discs";
    fs::rename(discs, destination);
    moved[0].path = moved[1].path = destination.string();
    assert(keys(Scan(moved, {}, &reloaded)) == std::set<std::string>{cube_key});
    assert(reloaded.stats().hits == 0 && reloaded.stats().reads == 2 && !Resolve(cube_key, roots));
    const auto resolved = Resolve(cube_key, moved);
    assert(resolved && resolved->path == fs::canonical(destination / "Disc.iso").string());
    moved[1].id = "relabelled";
    const auto relabelled = Key({System::gamecube, "relabelled", "Disc.iso"});
    assert(keys(Scan(moved, {}, &reloaded)) == std::set<std::string>{relabelled});
    assert(reloaded.stats().hits == 2 && reloaded.stats().reads == 0);
}

static void DeferredCatalogSystems(const fs::path& base) {
    struct Fixture { System system; const char* id; const char* filename; };
    constexpr Fixture fixtures[]{
        {System::psp, "psp", "Example.ISO"},
        {System::psp, "psp", "Original.ELF"},
        {System::psp, "psp", "Packaged.PBP"},
        {System::dreamcast, "dreamcast", "Example.GDI"},
        {System::dreamcast, "dreamcast", "Original.ELF"},
    };
    std::vector<Root> roots;
    std::set<std::string> expected;
    for (const auto& fixture : fixtures) {
        const auto& descriptor = Describe(fixture.system);
        assert(descriptor.id == fixture.id);
        if (fixture.system == System::dreamcast) {
            assert(descriptor.status == Status::development && NativeCoreIncluded(fixture.system));
            const std::string_view filename(fixture.filename);
            assert(NativeSetupProblem(fixture.system, base.string(), filename).empty() == filename.ends_with(".ELF"));
        } else {
            assert(descriptor.status == Status::development && !NativeCoreIncluded(fixture.system));
            assert(descriptor.core == "ppsspp");
            const std::string_view filename(fixture.filename);
            assert(NativeSetupProblem(fixture.system, base.string(), filename).empty() ==
                   (filename.ends_with(".ELF") || filename.ends_with(".PBP")));
        }
        const auto path = base / fixture.id / "games";
        Put(path / fixture.filename);
        Put(path / "Non-game.txt");
        if (std::none_of(roots.begin(), roots.end(), [&](const Root& root) { return root.system == fixture.system; }))
            roots.push_back({fixture.system, "usb", path.string()});
        expected.insert(Key({fixture.system, "usb", fixture.filename}));
    }
    Put(base / "dreamcast/games/Example.RAW"); // track beside the gdi
    const auto before = Tree(base);
    const auto scanned = Scan(roots);
    assert(scanned.issues.empty() && scanned.games.size() == expected.size());
    for (const auto& game : scanned.games) {
        assert(expected.erase(game.key) == 1);
        const auto resolved = Resolve(game.key, roots);
        assert(resolved && resolved->path == game.path && resolved->system == game.system);
    }
    assert(expected.empty() && Tree(base) == before);
    assert(!AcceptsArchiveMember(System::neogeo, "Example.bin"));
    assert(AcceptsArchiveMember(System::neogeo, "Cartridges/Original.NEO"));
}

static void PlayStationCatalog(const fs::path& base) {
    const auto ps1 = base / "ps1";
    const auto ps2 = base / "ps2";
    Put(ps1 / "First.CUE", "FILE \"First.BIN\" BINARY\n  TRACK 01 MODE2/2352\n    INDEX 01 00:00:00\n");
    Put(ps1 / "First.BIN");
    Put(ps1 / "Second.CHD");
    Put(ps1 / "Third.PBP");
    Put(ps1 / "Unsupported.zip");
    Put(ps2 / "Owned.CHD");
    const std::vector<Root> roots{{System::ps1, "ps1", ps1.string()}, {System::ps2, "ps2", ps2.string()}};
    const auto scanned = Scan(roots);
    assert(scanned.issues.empty() && scanned.games.size() == 4);
    std::set<std::string> expected{Key({System::ps1, "ps1", "First.CUE"}), Key({System::ps1, "ps1", "Second.CHD"}),
                                   Key({System::ps1, "ps1", "Third.PBP"}), Key({System::ps2, "ps2", "Owned.CHD"})};
    for (const auto& game : scanned.games) {
        const auto resolved = Resolve(game.key, roots);
        assert(resolved && resolved->path == game.path && expected.erase(game.key) == 1);
    }
    assert(expected.empty() && Describe(System::ps1).core == "swanstation");
    assert(NativeSetupProblem(System::ps1, base.string()).empty()); // OpenBIOS is bundled with the core
}

static void ClassicFirmware(const fs::path& base) {
    const auto data = base.string();
    const auto folder = base / "systems/satellaview/bios";
    const auto firmware = folder / "BS-X.bin";
    const auto problem = [&] { return NativeFirmwareProblem(System::satellaview, data, "Game.BS"); };
    assert(problem().find(folder.string()) != std::string::npos);
    assert(NativeFirmwareProblem(System::satellaview, data, "Game.SFC").empty());
    assert(NativeFirmwareProblem(System::satellaview, data, "Game.ZIP").empty());
    assert(NativeFirmwareProblem(System::satellaview, data, "Game.7z").empty());
    assert(NativeFirmwareProblem(System::snes, data, "Game.sfc").empty());

    std::string header(1 << 20, '\0');
    Put(firmware, header);
    assert(!problem().empty());
    // A matching header and reset vector are needed in addition to the size.
    header[0x7fd5] = 0x20;
    header[0x7fd6] = static_cast<char>(0xe5);
    header[0x7ffd] = static_cast<char>(0x80);
    Put(firmware, header);
    assert(!problem().empty());
    header[0] = 0x78;
    Put(firmware, header);
    assert(problem().empty() && NativeFirmwareProblem(System::satellaview, data).empty());
    Put(firmware, header.substr(1));
    assert(!problem().empty());

    fs::rename(firmware, folder / "sample.bin");
    fs::create_symlink(folder / "sample.bin", firmware);
    assert(!problem().empty());
    fs::remove(firmware);
    assert(::mkfifo(firmware.c_str(), 0600) == 0 && !problem().empty());

    const auto fds = base / "systems/fds/bios/disksys.rom";
    assert(!NativeFirmwareProblem(System::fds, data).empty());
    Put(fds, std::string(8192, '\0'));
    assert(NativeFirmwareProblem(System::fds, data).empty());
}

static void PcEngineCatalog(const fs::path& base) {
    constexpr auto system = System::pcengine;
    const auto folder = base / "systems/pcengine";
    const auto games = folder / "games";
    const auto bios = folder / "bios";
    const auto firmware = bios / kPceSystemCard;
    const auto data = base.string();
    assert(Describe(system).core == "mednafen_pce");
    const std::array<std::string_view, 7> supported{"Sample.PCE", "Sample.TG16", "Sample.SGX", "Disc.CUE", "Disc.CHD",
                                                    "Sample.ZIP", "Sample.7z"};
    for (const auto name : supported) Put(games / name);
    Put(games / "Track.BIN");
    Put(games / "Other.PBP");
    const std::vector<Root> roots{{system, "default", games.string()}};
    const auto scanned = Scan(roots);
    assert(scanned.issues.empty() && scanned.games.size() == supported.size());
    for (const auto name : supported) {
        const auto game = Resolve(Key({system, "default", std::string(name)}), roots);
        assert(game && game->path == fs::canonical(games / name).string());
        const bool disc = name == "Disc.CUE" || name == "Disc.CHD";
        assert(NativeFirmwareRequired(system, name) == disc);
        assert(NativeFirmwareProblem(system, data, name).empty() != disc);
    }
    for (const auto name : {"Sample.PCE", "Sample.TG16", "Sample.SGX"})
        assert(AcceptsArchiveMember(system, name));
    for (const auto name : {"Disc.CUE", "Disc.CHD", "Track.BIN"})
        assert(!AcceptsArchiveMember(system, name));
    assert(NativeSetupProblem(system, data).find(firmware.filename().string()) != std::string::npos);

    Put(firmware, std::string(kPceSystemCardSize - 1, '\0'));
    assert(!NativeFirmwareProblem(system, data, "Disc.CHD").empty());
    Put(firmware, std::string(kPceSystemCardSize, '\0'));
    assert(NativeFirmwareProblem(system, data, "Disc.CUE").empty());
    fs::rename(firmware, bios / "copy.pce");
    fs::create_symlink(bios / "copy.pce", firmware);
    assert(!NativeFirmwareProblem(system, data, "Disc.CUE").empty());
    fs::remove(firmware);
    assert(::mkfifo(firmware.c_str(), 0600) == 0);
    assert(!NativeFirmwareProblem(system, data, "Disc.CHD").empty());
}

static void SegaCdCatalog(const fs::path& base) {
    const auto directory = base / "systems/segacd";
    const auto games = directory / "games";
    const auto bios = directory / "bios";
    const auto data = base.string();
    assert(Describe(System::genesis).core == Describe(System::segacd).core);
    Put(games / "Disc.CUE");
    Put(games / "Second.CHD");
    Put(games / "Track.BIN");
    const std::vector<Root> roots{{System::segacd, "default", games.string()}};
    const auto scanned = Scan(roots);
    assert(scanned.issues.empty() && scanned.games.size() == 2);
    assert(!Resolve(Key({System::segacd, "default", "Track.BIN"}), roots));
    assert(!AcceptsArchiveMember(System::segacd, "Disc.CUE"));
    assert(NativeSetupProblem(System::genesis, data).empty());
    const auto problem = NativeSetupProblem(System::segacd, data);
    assert(problem.find(bios.string()) != std::string::npos);
    for (auto name : kSegaCdBiosNames) assert(problem.find(name) != std::string::npos);

    const auto firmware = bios / kSegaCdBiosNames.front();
    Put(firmware, std::string(kSegaCdBiosSize - 1, '\0'));
    assert(!NativeFirmwareProblem(System::segacd, data, "Disc.CUE").empty());
    Put(firmware, std::string(kSegaCdBiosSize, '\0'));
    assert(NativeFirmwareProblem(System::segacd, data, "Disc.CUE").empty());
    fs::rename(firmware, bios / "copy.bin");
    fs::create_symlink(bios / "copy.bin", firmware);
    assert(!NativeFirmwareProblem(System::segacd, data, "Disc.CUE").empty());
    Put(bios / kSegaCdBiosNames.back(), std::string(kSegaCdBiosSize, '\0'));
    assert(NativeSetupProblem(System::segacd, data).empty());
}

static void SaturnCatalog(const fs::path& base) {
    constexpr auto system = System::saturn;
    const auto directory = base / "systems/saturn";
    const auto bios = directory / "bios";
    const auto games = directory / "games";
    const auto data = base.string();
    for (const auto name : {"Game.CUE", "Game.CHD", "Other.CCD", "Other.MDS", "Track.BIN"}) Put(games / name);
    const std::vector<Root> roots{{system, "default", games.string()}};
    const auto scanned = Scan(roots);
    assert(scanned.issues.empty() && scanned.games.size() == 4);
    assert(!Resolve(Key({system, "default", "Track.BIN"}), roots));
    assert(NativeSetupProblem(system, data, "Other.CCD") == kSaturnMediaProblem);
    assert(NativeSetupProblem(system, data, "Other.MDS") == kSaturnMediaProblem);
    const auto missing = NativeSetupProblem(system, data, "Game.CUE");
    assert(missing.find(bios.string()) != std::string::npos);
    for (const auto name : kSaturnBiosNames) assert(missing.find(name) != std::string::npos);
    const auto bios_file = bios / kSaturnBiosNames[0];
    Put(bios_file, std::string(kSaturnBiosSize - 1, '\0'));
    assert(!NativeSetupProblem(system, data, "Game.CHD").empty());
    Put(bios_file, std::string(kSaturnBiosSize, '\0'));
    assert(NativeSetupProblem(system, data, "Game.CHD").empty());
    fs::rename(bios_file, bios / "copy.bin");
    fs::create_symlink(bios / "copy.bin", bios_file);
    assert(!NativeSetupProblem(system, data, "Game.CHD").empty());
}

static void ArchiveCatalogFormats(const fs::path& base) {
    const std::set<System> supported{System::gb, System::gbc, System::gba, System::nes, System::vs, System::snes,
                                    System::satellaview, System::mastersystem, System::gamegear, System::pcengine,
                                    System::gamewatch, System::genesis, System::neogeo};
    for (const auto& descriptor : kSystems) {
        assert(Accepts(descriptor.system, "Collection.ZiP") == supported.contains(descriptor.system));
        assert(Accepts(descriptor.system, "Collection.7Z") == supported.contains(descriptor.system));
        assert(!AcceptsArchiveMember(descriptor.system, "Nested.zip"));
        assert(!AcceptsArchiveMember(descriptor.system, "Nested.7z"));
    }
    assert(AcceptsArchiveMember(System::gb, "folder/Original.GB"));
    assert(!AcceptsArchiveMember(System::gb, "Color.gbc"));
    assert(AcceptsArchiveMember(System::gbc, "Color.GBC") && AcceptsArchiveMember(System::gbc, "Color.CGB"));
    assert(!AcceptsArchiveMember(System::gbc, "Mono.gb") && Accepts(System::gbc, "Mono.gb"));
    assert(AcceptsArchiveMember(System::gba, "Advance.gba"));
    assert(AcceptsArchiveMember(System::nes, "Game.nes") && AcceptsArchiveMember(System::nes, "Game.unf"));
    assert(AcceptsArchiveMember(System::nes, "Game.unif") && !AcceptsArchiveMember(System::nes, "Game.fds"));
    assert(!AcceptsArchiveMember(System::nes, "Game.nes|unf"));
    assert(AcceptsArchiveMember(System::vs, "Arcade/Game.NES"));
    assert(!AcceptsArchiveMember(System::vs, "Game.unif") && !AcceptsArchiveMember(System::vs, "Game.fds"));
    assert(!AcceptsArchiveMember(System::vs, "../Other.nes"));
    assert(AcceptsArchiveMember(System::snes, "Game.sfc") && AcceptsArchiveMember(System::snes, "Game.smc"));
    assert(!AcceptsArchiveMember(System::snes, "Game.bs") && !AcceptsArchiveMember(System::snes, "Game.st"));
    assert(AcceptsArchiveMember(System::satellaview, "Satellaview/Memory.BS"));
    assert(AcceptsArchiveMember(System::satellaview, "Cartridge.SFC") && AcceptsArchiveMember(System::satellaview, "Cartridge.SMC"));
    assert(!AcceptsArchiveMember(System::satellaview, "Game.st") && !AcceptsArchiveMember(System::satellaview, "../Game.bs"));
    assert(AcceptsArchiveMember(System::mastersystem, "Sega/Game.SMS") && !AcceptsArchiveMember(System::mastersystem, "Game.gg"));
    assert(AcceptsArchiveMember(System::gamegear, "Sega/Game.GG") && !AcceptsArchiveMember(System::gamegear, "Game.sms"));
    assert(AcceptsArchiveMember(System::genesis, "Sega/Game.MD") && !AcceptsArchiveMember(System::genesis, "Game.cue"));
    assert(AcceptsArchiveMember(System::gamewatch, "Electronic/Original.MGW"));
    assert(!AcceptsArchiveMember(System::gamewatch, "bare.lua") && !AcceptsArchiveMember(System::gamewatch, "../Game.mgw"));
    for (const char* invalid : {"../Outside.gb", "/Outside.gb", "Nested\\Game.gb", "Folder.gb/", "x/.hidden.gb",
                               "__MACOSX/._Game.gb", "x/__MACOSX/Game.gb"})
        assert(!AcceptsArchiveMember(System::gb, invalid));

    const auto folder = base / "classic-archives";
    const std::vector<Root> roots{{System::gb, "usb", folder.string()}, {System::gbc, "usb", folder.string()}};
    Put(folder / "Mono.ZIP", StoredZip({"Collection/Game.GB"}));
    Put(folder / "Color.zip", StoredZip({"Color.gbc"}));
    Put(folder / "Alt.zip", StoredZip({"Color.CGB"}));
    Put(folder / "Mixed.zip", StoredZip({"Original.gb", "Color.gbc"}));
    Put(folder / "Mismatch.zip", [] {
        auto bytes = StoredZip({"Color.gbc"});
        const auto offset = bytes.find("Color.gbc", 30 + std::string_view("Color.gbc").size());
        assert(offset != bytes.npos);
        bytes.replace(offset, 9, "Other.gba");
        return bytes;
    }());
    Put(folder / "Ancillary.zip", StoredZip({"README.txt"}));
    Put(folder / "Helper.zip", StoredZip({"__MACOSX/Game.gbc"}));
    Put(folder / "FolderFirst.zip", StoredZip({"Content.gbc/"}));
    Put(folder / "Unreadable.zip", "Not a ZIP file");
    Put(folder / "Truncated.zip", StoredZip({"Color.gbc"}).substr(0, 40));
    Put(folder / "Encrypted.zip", [] {
        auto bytes = StoredZip({"Color.gbc"});
        bytes[6] = 1;
        return bytes;
    }());
    Put(folder / "Loose.gb");
    // A 7z signature alone, or even a damaged header, stays visible so the
    // launch-time decoder can give an actionable error.
    Put(folder / "Packed.7Z", "\x37\x7a\xbc\xaf\x27\x1c");
    Put(folder / "Damaged.7z", "Not a 7z file");
    fs::create_symlink(folder / "Mono.ZIP", folder / "Linked.zip");
    fs::create_symlink(folder / "Packed.7Z", folder / "Linked.7z");
    assert(::mkfifo((folder / "Pipe.zip").c_str(), 0600) == 0);
    assert(::mkfifo((folder / "Pipe.7z").c_str(), 0600) == 0);

    const auto listed = Scan(roots);
    std::set<std::string> expected;
    for (const System system : {System::gb, System::gbc}) {
        for (const char* name : {"Ancillary.zip", "Helper.zip", "FolderFirst.zip", "Unreadable.zip", "Truncated.zip",
                                 "Encrypted.zip", "Mixed.zip", "Mismatch.zip", "Loose.gb", "Packed.7Z", "Damaged.7z"})
            expected.insert(Key({system, "usb", name}));
    }
    expected.insert(Key({System::gb, "usb", "Mono.ZIP"}));
    expected.insert(Key({System::gbc, "usb", "Color.zip"}));
    expected.insert(Key({System::gbc, "usb", "Alt.zip"}));
    assert(listed.issues.empty() && listed.games.size() == expected.size());
    for (const auto& game : listed.games) {
        assert(expected.erase(game.key) == 1);
        assert(Resolve(game.key, roots)->path == game.path);
    }
    assert(expected.empty());
    assert(!Resolve(Key({System::gb, "usb", "Color.zip"}), {roots[0]}));
    assert(!Resolve(Key({System::gbc, "usb", "Mono.ZIP"}), {roots[1]}));
    assert(!Resolve(Key({System::gb, "usb", "Linked.zip"}), roots));
    assert(!Resolve(Key({System::gb, "usb", "Pipe.zip"}), roots));
    assert(!Resolve(Key({System::gbc, "usb", "Linked.7z"}), roots));
    assert(!Resolve(Key({System::gbc, "usb", "Pipe.7z"}), roots));
    const auto mono = Resolve(Key({System::gb, "usb", "Mono.ZIP"}), roots);
    assert(mono && mono->format == "ZIP" && mono->name == "Mono");
    const auto packed = Resolve(Key({System::gbc, "usb", "Packed.7Z"}), roots);
    assert(packed && packed->format == "7Z" && packed->name == "Packed");

    const auto arcade = folder / "arcade";
    const auto home = folder / "nes";
    Put(arcade / "Fixture.NES");
    Put(arcade / "Fixture.zip", StoredZip({"Arcade/Fixture.NES"}));
    Put(arcade / "Fixture.7Z", "\x37\x7a\xbc\xaf\x27\x1c");
    Put(arcade / "Wrong.fds");
    Put(home / "Fixture.zip", StoredZip({"Fixture.nes"}));
    const std::vector<Root> typed{{System::vs, "arcade", arcade.string()}, {System::nes, "nes", home.string()}};
    const auto sides = Scan(typed);
    assert(sides.issues.empty() && sides.games.size() == 4);
    for (const auto& game : sides.games) {
        const auto resolved = Resolve(game.key, typed);
        assert(resolved && resolved->system == game.system && resolved->path == game.path);
        assert(Describe(game.system).core == (game.system == System::vs ? "mesen" : "fceumm"));
    }
    assert(Resolve(Key({System::vs, "arcade", "Fixture.zip"}), typed));
    assert(!Resolve(Key({System::vs, "nes", "Fixture.zip"}), typed));
    assert(!Resolve(Key({System::nes, "arcade", "Fixture.NES"}), typed));

    const auto sega = folder / "sega";
    Put(sega / "Master.SMS");
    Put(sega / "Handheld.GG");
    Put(sega / "Master.zip", StoredZip({"Original.sms"}));
    Put(sega / "Handheld.ZIP", StoredZip({"Cartridges/Original.GG"}));
    const std::vector<Root> sega_roots{{System::mastersystem, "usb", sega.string()},
                                       {System::gamegear, "usb", sega.string()}};
    expected = {Key({System::mastersystem, "usb", "Master.SMS"}), Key({System::mastersystem, "usb", "Master.zip"}),
                Key({System::gamegear, "usb", "Handheld.GG"}), Key({System::gamegear, "usb", "Handheld.ZIP"})};
    const auto sega_result = Scan(sega_roots);
    assert(sega_result.issues.empty() && sega_result.games.size() == expected.size());
    for (const auto& game : sega_result.games) {
        assert(expected.erase(game.key) == 1);
        assert(Resolve(game.key, sega_roots)->path == game.path);
    }
    assert(!Resolve(Key({System::mastersystem, "usb", "Handheld.ZIP"}), sega_roots));
    assert(!Resolve(Key({System::gamegear, "usb", "Master.zip"}), sega_roots));

    const auto watch = folder / "electronic";
    Put(watch / "Original.MGW");
    Put(watch / "Original.zip", StoredZip({"Collection/original.MGW"}));
    Put(watch / "Loose.lua");
    const std::vector<Root> watch_roots{{System::gamewatch, "usb", watch.string()}};
    const auto watch_result = Scan(watch_roots);
    assert(watch_result.issues.empty() && watch_result.games.size() == 2);
    for (const auto name : {"Original.MGW", "Original.zip"}) {
        const auto game = Resolve(Key({System::gamewatch, "usb", name}), watch_roots);
        assert(game && game->path == fs::canonical(watch / name).string());
    }
    assert(NativeSetupProblem(System::gamewatch, base.string()).empty());
}

static void Ps2HomebrewCatalog(const fs::path& base) {
    const auto folder = base / "ps2-elf-fixtures";
    const std::vector<Root> roots{{System::ps2, "usb", folder.string()}, {System::nes, "same", folder.string()}};
    std::string elf(0x200, '\0');
    const auto put = [](std::string& bytes, std::size_t at, std::uint32_t value, unsigned width = 4) {
        for (unsigned i = 0; i < width; ++i) bytes[at + i] = static_cast<char>((value >> (8 * i)) & 255);
    };
    const char magic[]{0x7f, 'E', 'L', 'F', 1, 1, 1, 0, 1};
    std::copy(std::begin(magic), std::end(magic), elf.begin());
    put(elf, 16, 2, 2); put(elf, 18, 8, 2); put(elf, 20, 1);
    put(elf, 24, 0x00100000); put(elf, 28, 52); put(elf, 32, 0x180);
    put(elf, 36, 0x20920025); put(elf, 40, 52, 2); put(elf, 42, 32, 2);
    put(elf, 44, 2, 2); put(elf, 46, 40, 2); put(elf, 48, 3, 2); put(elf, 50, 2, 2);
    // Match PS2SDK's ABIFLAGS alias within a normal LOAD segment.
    const std::uint32_t abi[]{0x70000003, 0x120, 0x00100020, 0x00100020, 24, 24, 4, 8};
    const std::uint32_t load[]{1, 0x100, 0x00100000, 0x00100000, 0x40, 0x80, 5, 0x80};
    for (unsigned i = 0; i < std::size(load); ++i) {
        put(elf, 52 + 4 * i, abi[i]);
        put(elf, 84 + 4 * i, load[i]);
    }
    const char names[] = "\0.text\0.shstrtab";
    std::copy(std::begin(names), std::end(names), elf.begin() + 0x160);
    const std::uint32_t text[]{1, 1, 6, 0x00100000, 0x100, 0x20, 0, 0, 4, 0};
    const std::uint32_t strings[]{7, 3, 0, 0, 0x160, sizeof(names), 0, 0, 1, 0};
    for (unsigned i = 0; i < std::size(text); ++i) {
        put(elf, 0x1a8 + 4 * i, text[i]);
        put(elf, 0x1d0 + 4 * i, strings[i]);
    }
    const auto valid_elf = [&](const std::string& bytes) {
        return HomebrewPs2::IsElf({reinterpret_cast<const std::uint8_t*>(bytes.data()), bytes.size()});
    };
    assert(valid_elf(elf));
    auto psp = elf;
    put(psp, 36, 0x10000001);
    assert(!valid_elf(psp) && !valid_elf(elf.substr(0, 0x1e0)));
    Put(folder / "Original Homebrew.ELF", elf);
    Put(folder / "Portable Title.elf", psp);
    Put(folder / "Truncated.elf", elf.substr(0, 0x1e0));
    Put(folder / "Plain Text.elf", "not an executable");
    Put(folder / "Normal Disc.iso");
    fs::create_symlink(folder / "Original Homebrew.ELF", folder / "Linked.elf");

    assert(Accepts(System::ps2, "Original Homebrew.ELF") && !Accepts(System::nes, "Original Homebrew.ELF"));
    const auto scanned = Scan(roots);
    assert(scanned.issues.empty() && scanned.games.size() == 2);
    const auto key = Key({System::ps2, "usb", "Original Homebrew.ELF"});
    const auto game = Resolve(key, roots);
    assert(game && game->key == key && game->system == System::ps2 && game->format == "ELF" &&
           game->name == "Original Homebrew" && game->bytes == elf.size() && !game->folder);
    assert(!NativeCoreIncluded(game->system) && Describe(game->system).status == Status::planned);
    for (const auto* file : {"Portable Title.elf", "Truncated.elf", "Plain Text.elf", "Linked.elf"})
        assert(!Resolve(Key({System::ps2, "usb", file}), roots));
    assert(Resolve(Key({System::ps2, "usb", "Normal Disc.iso"}), roots));
    std::cout << "PASS: typed PS2SDK ELF catalog and resolution, wrong-media and truncation checks, planned launch gate\n";
}

static void VitaCatalog(const fs::path& base) {
    using namespace Nightshade::Systems::Test;
    const auto& d = Describe(System::psvita);
    assert(kSystems.back().system == System::psvita && d.id == "psvita" &&
           d.name == "PlayStation Vita" && d.short_name == "PS Vita" && d.engine == Engine::vita3k &&
           d.core == "vita3k" && d.status == Status::development && !NativeCoreIncluded(System::psvita));
    assert(Accepts(System::psvita, "Original.VPK") && !Accepts(System::psvita, "Original.zip") &&
           !Accepts(System::psvita, "Original.pkg") && !Accepts(System::psvita, "PSVUPDAT.PUP"));
    const auto root = base / "systems/psvita/games";
    const std::vector<Root> roots{{System::psvita, "default", root.string()}};
    const auto defaults = DefaultRoots(base.string());
    assert(defaults.back().system == System::psvita && defaults.back().path == root.string());

    const auto sfo = SampleVitaSfo("Paper Comet \xE2\x85\xA1");
    const auto vpk = VitaZip({{"eboot.bin", kVitaBoot}, {"sce_sys/param.sfo", sfo},
                              {"assets/notes.txt", "Original resource"}});
    const auto folder = root / "Nested/Unpacked";
    Put(root / "Nested/Package.VPK", vpk);
    Put(folder / "eboot.bin", std::string(kVitaBoot));
    Put(folder / "sce_sys/param.sfo", sfo);
    Put(folder / "cover.png");
    const auto legacy = VitaSfo({{"CATEGORY", "gd"}, {"PSP2_DISP_VER", "00.000"}, {"TITLE", "   "},
                                 {"TITLE_ID", "NSHC00002"}});
    Put(root / "Fallback.vpk", VitaZip({{"sce_sys/param.sfo", legacy}, {"eboot.bin", kVitaBoot}}, 0));

    Put(root / "Wrong Firmware.PUP", vpk);
    Put(root / "Wrong Package.pkg", vpk);
    Put(root / "Wrong Archive.zip", vpk);
    Put(root / "Wrong Magic.vpk", "Plain text");
    Put(root / "Truncated.vpk", vpk.substr(0, vpk.size() - 1));
    Put(root / "Nested Archive.vpk", VitaZip({{"Nested/eboot.bin", kVitaBoot}, {"Nested/sce_sys/param.sfo", sfo}}));
    Put(root / "Incomplete.vpk", VitaZip({{"eboot.bin", kVitaBoot}, {"readme.txt", "original"}}));
    Put(root / "Duplicate.vpk", VitaZip({{"eboot.bin", kVitaBoot}, {"sce_sys/param.sfo", sfo},
                                        {"sce_sys/param.sfo", sfo}}));
    Put(root / "Outside Entry.vpk", VitaZip({{"eboot.bin", kVitaBoot}, {"sce_sys/param.sfo", sfo},
                                            {"../outside", "ignored text"}}));
    Put(root / "Package Data.vpk", VitaZip({{"eboot.bin", kVitaBoot}, {"sce_sys/param.sfo", sfo},
                                           {"sce_sys/package/metadata", "not read"}}));
    Put(root / "Large Metadata.vpk", VitaZip({{"eboot.bin", kVitaBoot},
                                             {"sce_sys/param.sfo", std::string(65537, 'a')}}));
    auto out_of_bounds = sfo;
    VitaWord(out_of_bounds, 12, 0xffffffff);
    Put(root / "Invalid Offset.vpk", VitaZip({{"eboot.bin", kVitaBoot}, {"sce_sys/param.sfo", out_of_bounds}}));
    auto wrong_id = sfo;
    const auto id_at = wrong_id.find("HB0001-NSHC00001");
    assert(id_at != std::string::npos);
    wrong_id[id_at + 7] = 'X';
    Put(root / "Invalid Identity.vpk", VitaZip({{"eboot.bin", kVitaBoot}, {"sce_sys/param.sfo", wrong_id}}));
    const auto non_game = VitaSfo({{"CATEGORY", "ac"}, {"PSP2_DISP_VER", "00.000"}, {"TITLE_ID", "NSHC00002"}});
    Put(root / "Wrong Category.vpk", VitaZip({{"eboot.bin", kVitaBoot}, {"sce_sys/param.sfo", non_game}}));
    Put(root / "Incomplete folder/eboot.bin", std::string(kVitaBoot));
    Put(root / "Package folder/eboot.bin", std::string(kVitaBoot));
    Put(root / "Package folder/sce_sys/param.sfo", sfo);
    Put(root / "Package folder/sce_sys/package/metadata", "not read");

    const auto outside = base / "vita-outside";
    Put(outside / "Other.vpk", vpk);
    Put(outside / "sce_sys/param.sfo", sfo);
    Put(outside / "eboot.bin", std::string(kVitaBoot));
    fs::create_symlink(outside / "Other.vpk", root / "Linked.vpk");
    fs::create_directory_symlink(outside, root / "Linked title");
    Put(root / "Linked metadata dir/eboot.bin", std::string(kVitaBoot));
    fs::create_directory_symlink(outside / "sce_sys", root / "Linked metadata dir/sce_sys");
    Put(root / "Linked metadata/eboot.bin", std::string(kVitaBoot));
    fs::create_directories(root / "Linked metadata/sce_sys");
    fs::create_symlink(outside / "sce_sys/param.sfo", root / "Linked metadata/sce_sys/param.sfo");
    Put(root / "Linked executable/sce_sys/param.sfo", sfo);
    fs::create_symlink(outside / "eboot.bin", root / "Linked executable/eboot.bin");

    const auto before = Tree(root);
    const auto scan = Scan(roots);
    assert(scan.issues.empty() && scan.games.size() == 3);
    const auto archive = Resolve(Key({System::psvita, "default", "Nested/Package.VPK"}), roots);
    assert(archive && !archive->folder && archive->format == "VPK" && archive->name == "Paper Comet II" &&
           archive->bytes == vpk.size());
    const auto unpacked = Resolve(Key({System::psvita, "default", "Nested/Unpacked"}), roots);
    assert(unpacked && unpacked->folder && unpacked->format == "Folder" && unpacked->name == archive->name &&
           unpacked->cover == fs::canonical(folder / "cover.png").string());
    const auto fallback = Resolve(Key({System::psvita, "default", "Fallback.vpk"}), roots);
    assert(fallback && fallback->name == "Fallback");
    assert(!Resolve(Key({System::psvita, "default", "Linked.vpk"}), roots));
    assert(!Resolve(Key({System::psvita, "default", "Linked metadata"}), roots));
    assert(!Resolve(Key({System::psvita, "default", "Invalid Identity.vpk"}), roots));
    assert(Tree(root) == before);
    using HomebrewVita::HasLaunchableArchive;
    assert(HasLaunchableArchive(archive->path));
    assert(HasLaunchableArchive(fallback->path));
    const auto check = fs::canonical(base) / "vita-launch.vpk";
    Put(check, VitaZip({{"eboot.bin", kVitaBoot}, {"sce_sys/param.sfo", sfo},
                        {"assets/", ""}, {"assets/empty.txt", ""}, {"assets/data.txt", "sample"}}));
    assert(HasLaunchableArchive(check));
    for (const auto& name : {"SCE_SYS/PACKAGE/sample", "SCE_PFS/sample", "usb:sample", "EBOOT.BIN"}) {
        Put(check, VitaZip({{"eboot.bin", kVitaBoot}, {"sce_sys/param.sfo", sfo}, {name, "sample"}}));
        assert(!HasLaunchableArchive(check));
    }
    Put(check, VitaZip({{"eboot.bin", kVitaBoot}, {"sce_sys/param.sfo", sfo},
                        {"assets", "file"}, {"assets/data.txt", "sample"}}));
    assert(!HasLaunchableArchive(check));
    auto corrupted = VitaZip({{"eboot.bin", kVitaBoot}, {"sce_sys/param.sfo", sfo},
                              {"assets/readme.txt", "unique resource text"}}, 0);
    const auto at = corrupted.find("unique resource text");
    assert(at != std::string::npos);
    corrupted[at] = 'U';
    Put(check, corrupted);
    assert(!HasLaunchableArchive(check));
    Put(root / "Nested/Package.VPK", "Changed since scan");
    assert(!Resolve(archive->key, roots));
    std::cout << "PASS: in-development PS Vita catalog, bounded VPK and folder recognition, SFO title and filename fallback, read-only and no launch\n";
}

static void VitaUnpackedPackage(const fs::path& temporary) {
    using namespace Nightshade::Systems::HomebrewVita;
    using namespace Nightshade::Systems::Test;
    const auto base = fs::canonical(temporary);
    const auto folder = base / "vita-unpacked";
    Put(folder / "eboot.bin", std::string(kVitaBoot));
    Put(folder / "sce_sys/param.sfo", SampleVitaSfo());
    Put(folder / "assets/nested/test.txt", "Original homebrew resource");
    Put(folder / "assets/empty.txt", "");
    fs::create_directories(folder / "assets/empty-folder");
    assert(NativeMediaProblem(System::psvita, folder.string(), true).empty());
    assert(NativeMediaProblem(System::psvita, folder.string()) == kVitaMediaProblem);

    const auto original = Tree(folder);
    std::vector<std::uint8_t> bytes, repeated;
    assert(FolderPackage(bytes).Write(folder) && FolderPackage(repeated).Write(folder) && bytes == repeated);
    const auto stage = base / "vita-stage.vpk";
    Put(stage, {reinterpret_cast<const char*>(bytes.data()), bytes.size()});
    assert(HasLaunchableArchive(stage) && ReadArchiveTitle(stage) == "Paper Comet II");
    mz_zip_archive zip{};
    assert(mz_zip_reader_init_mem(&zip, bytes.data(), bytes.size(), 0));
    const auto entry = mz_zip_reader_locate_file(&zip, "assets/nested/test.txt", nullptr, MZ_ZIP_FLAG_CASE_SENSITIVE);
    constexpr std::string_view expected = "Original homebrew resource";
    std::string content(expected.size(), '\0');
    assert(entry >= 0 && mz_zip_reader_extract_to_mem(&zip, entry, content.data(), content.size(), 0));
    assert(content == expected && mz_zip_reader_locate_file(&zip, "assets/empty-folder/", nullptr, 0) >= 0);
    assert(mz_zip_reader_end(&zip) && Tree(folder) == original);

    const auto outside = base / "vita-unpacked-outside.txt";
    Put(outside, "outside the selected application");
    const auto invalid = [&](std::string_view relative, const auto& create) {
        const auto path = folder / relative;
        create(path);
        assert(!FolderPackage(bytes).Write(folder));
        fs::remove_all(path);
    };
    invalid("assets/link.txt", [&](const auto& path) { fs::create_symlink(outside, path); });
    invalid("assets/hardlink", [&](const auto& path) { fs::create_hard_link(outside, path); });
    invalid("assets/named-pipe", [](const auto& path) { assert(::mkfifo(path.c_str(), 0600) == 0); });
    invalid("assets/C:relative", [](const auto& path) { Put(path); });
    invalid("sce_sys/Package", [](const auto& path) { fs::create_directory(path); });
    invalid("SCE_PFS", [](const auto& path) { fs::create_directory(path); });
    invalid("assets/large.bin", [](const auto& path) { Put(path); fs::resize_file(path, kMaxUnpackedBytes + 1); });
    if (!fs::exists(folder / "assets/EMPTY.txt"))
        invalid("assets/EMPTY.txt", [](const auto& path) { Put(path); });
    assert(Tree(folder) == original);
    std::cout << "PASS: deterministic unpacked Vita VPK, nested resources, bounded members, and link rejection\n";
}

int main(int argc, char** argv) {
    assert(argc == 2);
    const fs::path base = argv[1];
    std::set<std::string_view> ids;
    for (const auto& system : kSystems) {
        assert(ids.insert(system.id).second);
        assert(Find(system.id) == &system);
        assert(Describe(system.system).id == system.id);
    }
    assert(ids.size() == 34 && DefaultRoots(base.string()).size() == 33);
    assert(!Accepts(System::nes, "Game.nes.backup"));
    assert(Accepts(System::nes, "GAME.NES"));
    assert(Describe(System::sgb).core == "mgba" && Describe(System::sgb).status == Status::development);
    assert(Describe(System::switch1).status == Status::console_verified);
    assert(std::count_if(kSystems.begin(), kSystems.end(), [](const auto& descriptor) {
        return descriptor.status == Status::console_verified;
    }) == 1);
    assert(Accepts(System::sgb, "Game.gbc") && !Accepts(System::sgb, "Game.gba"));
    assert(!Accepts(System::switch2, "Game.nsp"));
    assert(!Accepts(System::nds, "game.cia"));

    const std::vector<Root> roots{{System::nes, "usb", (base / "nes").string()},
                                  {System::gb, "usb", (base / "gb").string()},
                                  {System::sgb, "usb", (base / "gb").string()},
                                  {System::wiiu, "internal", (base / "wiiu").string()},
                                  {System::switch2, "internal", (base / "switch2").string()}};
    Put(base / "nes/Collection/Same.NES");
    Put(base / "nes/Collection/Same.png");
    Put(base / "nes/.hidden.nes");
    Put(base / "nes/readme.txt");
    Put(base / "gb/Same.gb");
    Put(base / "wiiu/Adventure/code/game.rpx");
    Put(base / "wiiu/Adventure/content/data.bin");
    Put(base / "wiiu/Adventure/meta/meta.xml");
    Put(base / "switch2/Adventure/exefs/main");
    Put(base / "switch2/Adventure/romfs/data.bin");
    auto scan = Scan(roots);
    assert(scan.issues.empty() && scan.games.size() == 5);
    std::set<std::string> keys;
    for (const auto& game : scan.games) {
        assert(keys.insert(game.key).second);
        const auto identity = ParseKey(game.key);
        assert(identity && Key(*identity) == game.key);
        assert(Resolve(game.key, roots)->path == game.path);
    }
    const auto nes = std::find_if(scan.games.begin(), scan.games.end(), [](const auto& g) { return g.system == System::nes; });
    assert(nes != scan.games.end() && !nes->cover.empty() && nes->format == "NES");
    const std::string cartridge = nes->key;
    // Game roots can move without losing favorites/settings. Media absent at launch is an error.
    fs::rename(base / "nes", base / "moved");
    assert(!Resolve(cartridge, roots));
    auto moved = roots;
    moved[0].path = (base / "moved").string();
    assert(Resolve(cartridge, moved));
    assert(Scan(moved).games.size() == 5);
    fs::rename(base / "moved", base / "nes");

    // Neither a link outside the root, a link to a file, nor a recursion loop is a game.
    Put(base / "outside/Secret.nes");
    fs::create_directory_symlink(base / "outside", base / "nes/external");
    fs::create_directory_symlink(base / "nes", base / "nes/loop");
    fs::create_symlink(base / "outside/Secret.nes", base / "nes/linked.nes");
    assert(Scan(roots).games.size() == 5);
    assert(!Resolve(Key({System::nes, "usb", "external/Secret.nes"}), roots));
    assert(!Resolve(Key({System::nes, "usb", "linked.nes"}), roots));
    fs::remove(base / "nes/Collection/Same.NES");
    fs::create_symlink(base / "outside/Secret.nes", base / "nes/Collection/Same.NES");
    assert(!Resolve(cartridge, roots)); // replacement after the UI scan

    for (const std::string& relative : std::vector<std::string>{"../outside/Secret.nes", "/absolute.nes", "a/../b.nes", "a//b.nes", "a/./b.nes", "a\\b.nes", std::string("a\0.nes", 6)})
        assert(Key({System::nes, "usb", relative}).empty());
    for (const char* bad : {"nightshade-system:missing:usb:file.nes", "nightshade-system:nes:../usb:file.nes", "nightshade-system:nes:usb:../file.nes", "nightshade-system:nes", "file.nes"})
        assert(!ParseKey(bad));
    assert(ParseKey(Key({System::nes, "usb", "日本語: test.nes"})));
    auto duplicate = roots;
    duplicate.push_back(roots[1]);
    assert(!Resolve(Key({System::gb, "usb", "Same.gb"}), duplicate));
    auto duplicates = Scan(duplicate);
    assert(std::any_of(duplicates.issues.begin(), duplicates.issues.end(), [](const auto& i) { return i.problem == Problem::duplicate_root; }));
    auto overlapping = roots;
    overlapping.push_back({System::gb, "alias", (base / "gb").string()});
    assert(Scan(overlapping).games.size() == 4); // overlap deduplicates only within a system

    ScanOptions options;
    options.max_games = 1;
    auto bounded = Scan(roots, options);
    assert(bounded.games.size() == 1 && !bounded.issues.empty());
    options.max_entries = 0;
    assert(Scan(roots, options).games.empty());
    std::atomic<bool> stop{true};
    options.stop = &stop;
    auto cancelled = Scan(roots, options);
    assert(cancelled.games.empty() && cancelled.issues.size() == 1 && cancelled.issues[0].problem == Problem::cancelled);
    Put(base / "gb/nested/deeper/Other.gb");
    options = {};
    options.max_depth = 0;
    auto shallow = Scan({roots[1]}, options);
    assert(shallow.games.size() == 1 && shallow.issues.size() == 1);

    const auto configuration = ParseConfiguration(R"({"version":1,"roots":[{"system":"nes","id":"usb","path":"/mnt/usb0/Nintendo/NES"}]})", base.string());
    assert(configuration.error.empty() && configuration.roots.size() == 33);
    assert(std::count_if(configuration.roots.begin(), configuration.roots.end(), [](const auto& r) { return r.system == System::nes; }) == 1);
    for (const char* malformed : {"{}", "[]", "null", "{", R"({"version":2,"roots":[]})", R"({"version":1,"roots":[{"system":"nes","id":7,"path":"/tmp"}]})", R"({"version":1,"roots":[{"system":"nes","id":"usb","path":"/tmp/../roms"}]})", R"({"version":1,"roots":[{"system":"switch","id":"usb","path":"/tmp/roms"}]})"}) {
        const auto invalid = ParseConfiguration(malformed, base.string());
        assert(!invalid.error.empty() && invalid.roots.empty());
    }
    assert(!ParseConfiguration(std::string(65537, 'x'), base.string()).error.empty());
    const std::string twice = R"({"version":1,"roots":[{"system":"nes","id":"usb","path":"/one"},{"system":"nes","id":"usb","path":"/two"}]})";
    assert(!ParseConfiguration(twice, base.string()).error.empty());
    PlannedSystems(base);
    Ps2HomebrewCatalog(base);
    VitaCatalog(base);
    VitaUnpackedPackage(base);
    DeferredCatalogSystems(base / "deferred");
    PlayStationCatalog(base / "playstation");
    PcEngineCatalog(base / "pcengine");
    SegaCdCatalog(base / "sega-cd");
    SaturnCatalog(base / "saturn");
    ClassicFirmware(base / "firmware");
    AdditionalCatalogFormats(base);
    ThreeDsHomebrewTitles(base);
    WiiUHomebrewTitles(base);
    CheckHomebrew3dsExecutable(base / "3ds-executable/Lantern Grove.3DSX");
    ArchiveCatalogFormats(base);
    IncrementalProbes(base);
    std::cout << "PASS: 34-system catalog, stable identities, planned roots and launch gating, mixed library, folder dumps, media removal, symlink replacement, limits, cancellation, strict configuration, disc classification, 3DSX titles, Wii U casing, Switch 2 NUP listing, classic ZIP and 7z routing, media pruning and incremental header probes\n";
}
