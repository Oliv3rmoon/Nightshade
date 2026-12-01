// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#include "../../headless/systems/catalog.h"
#include "../../headless/systems/directory_fd.h"
#include "../../headless/systems/file_stamp.h"
#include "../../headless/systems/homebrew_wiiu.h"

#include <filesystem>
#include <iostream>
#include <nlohmann/json.hpp>

namespace {
using namespace Nightshade::Systems;
namespace fs = std::filesystem;
using Json = nlohmann::json;

bool DiagnosticMedia(const Game& game) {
    return game.system == System::wiiu && !game.folder && (game.format == "RPX" || game.format == "WUHB");
}

Json DescribeGame(const Game& game) {
    return {{"key", game.key}, {"name", game.name}, {"format", game.format}, {"path", game.path}};
}

void Print(const Json& item) {
    std::cout << item.dump(-1, ' ', false, Json::error_handler_t::replace) << '\n';
}

std::vector<std::uint8_t> ReadExecutable(const Game& game) {
    namespace WiiU = Nightshade::Systems::HomebrewWiiU;
    const fs::path path(game.path);
    const auto leaf = path.filename();
    int failure = 0;
    const int directory = OpenDirectoryNoLinks(path.parent_path().string(), failure);
    if (directory < 0) return {};
    const WiiU::Reader input(directory, leaf.c_str());
    ::close(directory);
    WiiU::Region executable{0, input.Size()};
    if (game.format == "WUHB") {
        const auto package = WiiU::ReadPackage(input);
        if (!package) return {};
        executable = package->executable;
    }
    return WiiU::ReadDiagnosticRpx(input, executable, 1u << 20);
}
} // namespace

int main(int argc, char** argv) {
    if (argc != 2 && argc != 3) return 2;
    const std::vector<Root> roots{{System::wiiu, "local", argv[1]}};
    if (argc == 2) {
        const auto scan = Scan(roots);
        if (!scan.issues.empty()) {
            std::cerr << "The Wii U Library could not be read.\n";
            return 1;
        }
        auto result = Json::array();
        for (const auto& game : scan.games) if (DiagnosticMedia(game)) result.push_back(DescribeGame(game));
        Print(result);
        return 0;
    }
    const auto game = Resolve(argv[2], roots);
    if (!game || !DiagnosticMedia(*game)) {
        std::cerr << "This Wii U homebrew selection is unavailable.\n";
        return 1;
    }
    const auto before = FileStamp::Read(game->path);
    const auto image = ReadExecutable(*game);
    if (!before || image.empty() || before != FileStamp::Read(game->path)) {
        std::cerr << "The Wii U executable could not be read or changed during selection.\n";
        return 1;
    }
    auto selected = DescribeGame(*game);
    selected["stamp"] = {before->device, before->inode, before->size, before->modified,
                         before->modified_ns, before->changed, before->changed_ns};
    Print(selected);
    std::cout.write(reinterpret_cast<const char*>(image.data()), static_cast<std::streamsize>(image.size()));
    return std::cout ? 0 : 1;
}
