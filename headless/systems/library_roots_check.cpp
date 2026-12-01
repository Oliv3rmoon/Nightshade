// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#include "library_roots.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>

namespace fs = std::filesystem;
using namespace Nightshade::Systems;

namespace {
void Write(const fs::path& path, const std::string& text) {
    std::ofstream file(path, std::ios::binary);
    assert(file.write(text.data(), static_cast<std::streamsize>(text.size())));
}

std::string Read(const fs::path& path) {
    std::ifstream file(path, std::ios::binary);
    assert(file);
    return {std::istreambuf_iterator<char>{file}, {}};
}

bool Has(const std::vector<Root>& roots, const Root& source) {
    return std::any_of(roots.begin(), roots.end(), [&](const Root& item) {
        return item.system == source.system && item.id == source.id && item.path == source.path;
    });
}
} // namespace

int main(int argc, char** argv) {
    assert(argc == 2);
    const auto scratch = fs::canonical(argv[1]);
    const auto data_folder = scratch / "application";
    const auto data = data_folder.string();
    const auto config_folder = data_folder / "config";
    const auto manual = config_folder / "systems.json";
    const auto managed = config_folder / "library-roots.json";
    const auto drive = scratch / "USB";
    const auto extra = drive / "Extra";
    const auto child = extra / "subfolder";
    const auto legacy = drive / "Legacy";
    fs::create_directories(data_folder);
    fs::create_directories(child);
    fs::create_directories(legacy);
    const auto defaults = ReadLibraryRoots(data);
    assert(defaults.error.empty() && defaults.managed.empty() &&
           defaults.roots.size() == DefaultRoots(data).size() && !fs::exists(config_folder));

    std::string error;
    assert(ChangeLibraryRoot(data, System::nes, extra.string(), true, error));
    const auto first = ReadLibraryRoots(data);
    assert(first.error.empty() && first.managed.size() == 1);
    const auto primary_extra = first.managed.front();
    assert(ValidRootId(primary_extra.id) && primary_extra.id.starts_with("managed-") &&
           Has(first.roots, primary_extra) && first.roots.back().id == primary_extra.id);

    const auto legacy_text = "{\"version\":1,\"roots\":[{\"system\":\"nes\",\"id\":\"user-drive\",\"path\":\"" +
                             legacy.string() + "\"}]}";
    Write(manual, legacy_text);
    const Root legacy_root{System::nes, "user-drive", legacy.string()};
    auto current = ReadLibraryRoots(data);
    assert(current.error.empty() && Has(current.roots, legacy_root) && current.roots.back().id == primary_extra.id);
    assert(!Has(current.roots, {System::nes, "default", (data_folder / "systems/nes/games").string()}));
    const auto initial_bytes = Read(managed);
    for (const auto& refused : {extra, child, legacy, scratch.root_path()}) {
        assert(!ChangeLibraryRoot(data, System::nes, refused.string(), true, error) && !error.empty());
        assert(Read(managed) == initial_bytes && Read(manual) == legacy_text);
    }

    // A later parent adds its other games and preserves the child's first
    // claim on the existing cartridge.
    const auto shared_rom = extra / "retained.nes";
    const auto new_rom = drive / "parent-only.nes";
    Write(shared_rom, "earlier child");
    Write(new_rom, "later parent");
    assert(ChangeLibraryRoot(data, System::nes, drive.string(), true, error));
    current = ReadLibraryRoots(data);
    assert(current.error.empty() && current.managed.size() == 2 &&
           current.managed[0].id == primary_extra.id && current.managed[1].path == drive.string());
    const auto scan = Scan(current.roots);
    assert(scan.games.size() == 2);
    const auto earlier_key = Key({System::nes, primary_extra.id, "retained.nes"});
    const auto parent_key = Key({System::nes, current.managed[1].id, "parent-only.nes"});
    const auto listed = [&](const std::string& key) {
        return std::any_of(scan.games.begin(), scan.games.end(), [&](const Game& game) { return game.key == key; });
    };
    assert(listed(earlier_key) && listed(parent_key));

    // The old systems.json path allowed links to user-maintained config.
    const auto manual_target = scratch / "my-systems.json";
    fs::rename(manual, manual_target);
    fs::create_symlink(manual_target, manual);
    assert(Has(ReadLibraryRoots(data).roots, legacy_root));
    assert(ChangeLibraryRoot(data, System::nes, drive.string(), false, error));
    assert(fs::is_symlink(manual) && Read(manual_target) == legacy_text);
    fs::remove(manual);
    fs::rename(manual_target, manual);

    fs::create_directory_symlink(drive, scratch / "aliased");
    assert(!ChangeLibraryRoot(data, System::nes, (scratch / "aliased/Extra/subfolder").string(), true, error));
    Write(legacy / "not-a-directory", "regular file");
    assert(!ChangeLibraryRoot(data, System::nes, (legacy / "not-a-directory").string(), true, error));
    assert(!ChangeLibraryRoot(data, System::switch1, extra.string(), true, error));
    assert(!ChangeLibraryRoot(data, System::nes, legacy.string(), false, error));
    assert(ChangeLibraryRoot(data, System::gb, extra.string(), true, error));
    current = ReadLibraryRoots(data);
    assert(current.managed.size() == 2 && current.managed.at(1).system == System::gb);

    // A later manual ancestor takes priority. The managed record stays
    // available for forgetting and keeps its original identity.
    const auto conflict_text = "{\"version\":1,\"roots\":[{\"system\":\"nes\",\"id\":\"user-drive\",\"path\":\"" +
                               drive.string() + "\"}]}";
    Write(manual, conflict_text);
    current = ReadLibraryRoots(data);
    assert(current.error.empty() && Has(current.managed, primary_extra) && !Has(current.roots, primary_extra));
    assert(Has(current.roots, {System::nes, "user-drive", drive.string()}));
    Write(manual, legacy_text);

    const auto absent = drive / "reconnected elsewhere";
    fs::rename(extra, absent);
    current = ReadLibraryRoots(data);
    assert(current.error.empty() && Has(current.managed, primary_extra) && Has(current.roots, primary_extra));
    assert(!Resolve(Key({System::nes, primary_extra.id, "game.nes"}), current.roots));
    assert(ChangeLibraryRoot(data, System::nes, extra.string(), false, error));
    assert(!Has(ReadLibraryRoots(data).managed, primary_extra));
    fs::rename(absent, extra);
    assert(ChangeLibraryRoot(data, System::nes, extra.string(), true, error));
    assert(Has(ReadLibraryRoots(data).managed, primary_extra));
    Write(extra / "game.nes", "catalog fixture");
    assert(Resolve(Key({System::nes, primary_extra.id, "game.nes"}), ReadLibraryRoots(data).roots));

    auto deep = extra;
    for (unsigned level = 0; level <= ScanOptions{}.max_depth; ++level)
        deep /= "nested";
    const auto deep_rom = deep / "deeper.nes";
    fs::create_directories(deep);
    Write(deep_rom, "below the original root's scan depth");
    const auto shallow_scan = Scan(ReadLibraryRoots(data).roots);
    assert(std::none_of(shallow_scan.games.begin(), shallow_scan.games.end(), [&](const Game& game) {
        return game.path == deep_rom.string();
    }));
    assert(ChangeLibraryRoot(data, System::nes, deep.string(), true, error));
    current = ReadLibraryRoots(data);
    assert(current.error.empty() && current.managed.back().path == deep.string());
    const auto deep_key = Key({System::nes, current.managed.back().id, "deeper.nes"});
    const auto deep_game = Resolve(deep_key, current.roots);
    assert(deep_game && deep_game->path == deep_rom.string());
    const auto deeper_scan = Scan(current.roots);
    assert(std::any_of(deeper_scan.games.begin(), deeper_scan.games.end(), [&](const Game& game) {
        return game.key == deep_key;
    }));
    assert(ChangeLibraryRoot(data, System::nes, deep.string(), false, error));

    // The inactive managed folder must not prevent another registration
    // beyond the active manual parent's actual scan depth.
    Write(manual, conflict_text);
    current = ReadLibraryRoots(data);
    assert(Has(current.managed, primary_extra) && !Has(current.roots, primary_extra));
    const auto from_manual = deep.parent_path();
    Write(from_manual / "from-manual-depth.nes", "beyond the active manual root");
    assert(ChangeLibraryRoot(data, System::nes, from_manual.string(), true, error));
    current = ReadLibraryRoots(data);
    const auto new_key = Key({System::nes, current.managed.back().id, "from-manual-depth.nes"});
    assert(Resolve(new_key, current.roots));
    assert(ChangeLibraryRoot(data, System::nes, from_manual.string(), false, error));
    Write(manual, legacy_text);

    // Malformed, oversized, special-file and aliased configs remain intact.
    const auto good = Read(managed);
    for (const std::string& malformed : {std::string{"{"}, std::string(65537, 'x')}) {
        Write(managed, malformed);
        current = ReadLibraryRoots(data);
        assert(!current.error.empty() && current.managed.empty() && Has(current.roots, legacy_root));
        assert(!ChangeLibraryRoot(data, System::nes, extra.string(), false, error));
        assert(Read(managed) == malformed && Read(manual) == legacy_text);
    }
    fs::remove(managed);
    assert(::mkfifo(managed.c_str(), 0600) == 0);
    assert(!ReadLibraryRoots(data).error.empty());
    fs::remove(managed);
    const auto unrelated = scratch / "unrelated.json";
    Write(unrelated, good);
    fs::create_symlink(unrelated, managed);
    assert(!ReadLibraryRoots(data).error.empty() && Has(ReadLibraryRoots(data).roots, legacy_root));
    assert(!ChangeLibraryRoot(data, System::nes, extra.string(), false, error));
    assert(fs::is_symlink(managed) && Read(unrelated) == good);
    fs::remove(managed);
    Write(managed, good);
    Write(manual, "{");
    assert(!ReadLibraryRoots(data).error.empty());
    assert(!ChangeLibraryRoot(data, System::nes, extra.string(), false, error));
    assert(Read(manual) == "{" && Read(managed) == good);
    Write(manual, legacy_text);

    const auto aliased_data = scratch / "aliased application";
    fs::create_directory(aliased_data);
    fs::create_directory_symlink(config_folder, aliased_data / "config");
    assert(!ReadLibraryRoots(aliased_data.string()).error.empty());

    if (geteuid() != 0) {
        fs::permissions(config_folder, fs::perms::owner_read | fs::perms::owner_exec);
        assert(!ChangeLibraryRoot(data, System::nes, extra.string(), false, error));
        assert(Read(managed) == good);
        fs::permissions(config_folder, fs::perms::owner_all);
    }

    std::array<bool, 4> changed{};
    {
        std::vector<std::jthread> writers;
        for (std::size_t i = 0; i < changed.size(); ++i) {
            const auto folder = drive / ("separate-" + std::to_string(i));
            fs::create_directory(folder);
            writers.emplace_back([&, i, folder] {
                std::string problem;
                changed[i] = ChangeLibraryRoot(data, System::nes, folder.string(), true, problem);
            });
        }
    }
    current = ReadLibraryRoots(data);
    assert(std::all_of(changed.begin(), changed.end(), [](bool ok) { return ok; }));
    assert(current.error.empty() && current.managed.size() == 2 + changed.size() &&
           Has(current.roots, primary_extra) && Read(manual) == legacy_text);
    for (const auto& entry : fs::directory_iterator(config_folder)) {
        assert(!entry.path().filename().string().starts_with("library-roots.json.pending."));
    }

    std::cout << "Library roots: legacy priority, stable IDs, offline forget, alias and malformed rejection, concurrent atomic edits PASS\n";
}
