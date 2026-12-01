// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#include "discovery.h"
#include "vita_catalog_fixture.h"

#include <cassert>
#include <filesystem>
#include <fstream>
#include <iostream>

namespace fs = std::filesystem;
using namespace Nightshade::Systems;

static void Put(const fs::path& path) {
    fs::create_directories(path.parent_path());
    std::ofstream bytes(path, std::ios::binary);
    assert(bytes << "synthetic discovery fixture");
}

int main(int argc, char** argv) {
    assert(argc == 2);
    fs::create_directories(argv[1]);
    const auto base = fs::canonical(argv[1]);
    const auto library = base / "library";

    assert(FolderContains("/games/nes", "/games/nes"));
    assert(FolderContains("/games/nes/game.NES", "/games/nes/"));
    assert(FolderContains("/games/nes/", "/games/nes"));
    assert(FolderContains("/games", "/") && !FolderContains("games", "/"));
    assert(!FolderContains("/games/nes-compilation", "/games/nes"));
    assert(!FolderContains("/games", "") && !FolderContains("/games/nested", "games"));
    assert(RootScansFolder("/games/", "/games"));
    assert(!RootScansFolder("/games-old/nes", "/games"));

    Put(library / "A/Original.nes");
    Put(library / "A/Sub/Another.UNF");
    Put(library / "A-Collection/Game.NES");
    Put(library / "Covered/Already there.nes");
    Put(library / "Covered/Nested/Already there too.nes");
    Put(library / "Other Game Boy/Game.gb");
    Put(library / "Other Game Boy/readme.txt");
    Put(base / "outside/Outside.nes");
    fs::create_directory_symlink(base / "outside", library / "external");
    fs::create_symlink(base / "outside/Outside.nes", library / "External.nes");
    fs::create_directory_symlink(library / "Covered", base / "covered-alias");
    const std::vector<Root> known{
        {System::nes, "current", (library / "Covered").string()},
        {System::nes, "alias", (base / "covered-alias").string()},
        {System::gb, "not-nes", (library / "A").string()},
    };

    const auto suggested = SuggestGameFolders(System::nes, library.string(), known);
    assert(suggested.error.empty() && !suggested.limited && suggested.folders.size() == 2);
    assert(suggested.folders[0].path == (library / "A").string() && suggested.folders[0].games == 2);
    assert(suggested.folders[1].path == (library / "A-Collection").string() && suggested.folders[1].games == 1);
    assert(SuggestGameFolders(System::nes, (library / "Covered/Nested").string(), known).folders.empty());
    const auto boy = SuggestGameFolders(System::gb, library.string(), known);
    assert(boy.error.empty() && boy.folders.size() == 1 && boy.folders[0].games == 1);
    assert(boy.folders[0].path == (library / "Other Game Boy").string());

    Put(library / "Loose.nes");
    const auto with_loose = SuggestGameFolders(System::nes, library.string(), known);
    assert(with_loose.error.empty() && with_loose.folders.size() == 1);
    assert(with_loose.folders[0].path == library.string() && with_loose.folders[0].games == 4);

    Put(base / "wiiu/Title/Code/Game.rpx");
    Put(base / "wiiu/Title/Content/data.bin");
    Put(base / "wiiu/Title/Meta/meta.xml");
    const auto folder_game = SuggestGameFolders(System::wiiu, (base / "wiiu").string(), {});
    assert(folder_game.error.empty() && !folder_game.limited && folder_game.folders.size() == 1);
    assert(folder_game.folders[0].path == (base / "wiiu").string() && folder_game.folders[0].games == 1);

    {
        using namespace Nightshade::Systems::Test;
        const auto vita = base / "vita";
        const auto package = VitaZip({{"eboot.bin", kVitaBoot}, {"sce_sys/param.sfo", SampleVitaSfo()}});
        Put(vita / "Vita homebrew/Example.VPK");
        std::ofstream(vita / "Vita homebrew/Example.VPK", std::ios::binary | std::ios::trunc) << package;
        Put(vita / "Other/Invalid.VPK");
        const auto suggestions = SuggestGameFolders(System::psvita, vita.string(), {});
        assert(suggestions.error.empty() && !suggestions.limited && suggestions.folders.size() == 1);
        assert(suggestions.folders[0].path == (vita / "Vita homebrew").string() && suggestions.folders[0].games == 1);
        assert(SuggestGameFolders(System::psp, vita.string(), {}).folders.empty());
    }

    ScanOptions bounded;
    bounded.max_games = 1;
    const auto partial = SuggestGameFolders(System::nes, library.string(), known, bounded);
    assert(partial.error.empty() && partial.limited && partial.folders.size() == 1);
    assert(partial.folders[0].games == 1);
    bounded.max_entries = 0;
    const auto empty_partial = SuggestGameFolders(System::nes, library.string(), known, bounded);
    assert(empty_partial.error.empty() && empty_partial.limited && empty_partial.folders.empty());
    const std::atomic<bool> stop{true};
    bounded.stop = &stop;
    const auto cancelled = SuggestGameFolders(System::nes, library.string(), known, bounded);
    assert(!cancelled.error.empty() && !cancelled.limited && cancelled.folders.empty());

    fs::create_directory_symlink(library, base / "link-to-library");
    for (const auto& selected : {std::string{"/"}, std::string{"relative"}, library.string() + "/../outside",
                                 (base / "missing").string(), (base / "link-to-library").string(),
                                 (base / "link-to-library/A").string(), (library / "External.nes").string()}) {
        const auto refused = SuggestGameFolders(System::nes, selected, {});
        assert(!refused.error.empty() && !refused.limited && refused.folders.empty());
    }
    assert(!SuggestGameFolders(System::switch1, library.string(), {}).error.empty());
    assert(!SuggestGameFolders(static_cast<System>(255), library.string(), {}).error.empty());

    // The existing root reaches depth eight, but explicitly choosing a deeper
    // folder or one that the root prunes should still reveal its games.
    const auto covered = library / "Covered";
    const auto eight = covered / "one/two/three/four/five/six/seven/eight";
    const auto nine = eight / "nine";
    assert(RootScansFolder(eight.string(), covered.string()));
    assert(!RootScansFolder(nine.string(), covered.string()));
    Put(nine / "Deep.nes");
    const auto media = covered / "MaNuAls";
    Put(media / "Pruned.nes");
    assert(RootScansFolder(media.string(), covered.string()));
    Put(covered / "gamelist.xml");
    const auto downloaded = covered / "Downloaded_Media";
    const auto hidden = covered / ".hidden";
    Put(downloaded / "Media.nes");
    Put(hidden / "Hidden.nes");
    for (const auto& folder : {nine, media, downloaded, hidden}) {
        assert(!RootScansFolder(folder.string(), covered.string()));
        assert(RootScansFolder(folder.string(), folder.string()));
        const auto uncovered = SuggestGameFolders(System::nes, folder.string(), known);
        assert(uncovered.error.empty() && !uncovered.limited && uncovered.folders.size() == 1);
        assert(uncovered.folders[0].path == folder.string() && uncovered.folders[0].games == 1);
    }
    const auto already_indexed = Scan({known[0]});
    assert(already_indexed.games.size() == 2);
    std::cout << "PASS: typed folder discovery, registered roots, pruned and deep folders, parent/child coalescing, bounds, cancellation and symlinks\n";
}
