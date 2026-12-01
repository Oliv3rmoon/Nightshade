// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#include "rom_archive.h"

#include <algorithm>
#include <cassert>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>

namespace {
constexpr std::string_view kRom = "NIGHTSHADE-7Z-SYNTHETIC-ROM-v1";
constexpr std::string_view kFilename = "Ångström🧩.GBA";

std::vector<std::uint8_t> Read(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    assert(file);
    std::vector<std::uint8_t> result(std::istreambuf_iterator<char>{file}, {});
    assert(!result.empty());
    return result;
}

bool AcceptsGba(std::string_view name) {
    return name.ends_with(".GBA") || name.ends_with(".gba");
}
} // namespace

int main(int argc, char** argv) {
    assert(argc == 2);
    const std::filesystem::path directory(argv[1]);
    std::string error;
    for (const auto* name : {"good-solid.7z", "good-separate.7z", "stored.7z"}) {
        const auto bytes = Read(directory / name);
        const auto result = Nightshade::Systems::Extract7zRom(bytes, AcceptsGba, error);
        if (!result) std::cerr << name << " failed: " << error << '\n';
        assert(result && error.empty() && result->filename == kFilename);
        assert(result->member_path == std::string("library/") + std::string(kFilename));
        assert(std::equal(result->bytes.begin(), result->bytes.end(), kRom.begin(), kRom.end()));
    }

    const auto reject = [&](const char* fixture, std::string_view expected_error) {
        const auto result = Nightshade::Systems::Extract7zRom(Read(directory / fixture), AcceptsGba, error);
        if (result || error.find(expected_error) == std::string::npos) std::cerr << fixture << ": " << error << '\n';
        assert(!result && error.find(expected_error) != std::string::npos);
    };
    reject("duplicate.7z", "multiple supported games");
    reject("encrypted-header.7z", "encrypted or uses unsupported compression");
    reject("encrypted-data.7z", "encrypted or uses unsupported compression");
    reject("absolute.7z", "unsafe game entry");
    reject("symlink.7z", "unsafe game entry");
    reject("too-many.7z", "more than 256 entries");
    reject("large-solid.7z", "solid 7z block is larger than 128 MiB");

    auto bytes = Read(directory / "stored.7z");
    const auto payload = std::search(bytes.begin(), bytes.end(), kRom.begin(), kRom.end());
    assert(payload != bytes.end());
    *payload ^= 1;
    assert(!Nightshade::Systems::Extract7zRom(bytes, AcceptsGba, error) && error.find("checksum") != std::string::npos);
    bytes.resize(bytes.size() / 2);
    assert(!Nightshade::Systems::Extract7zRom(bytes, AcceptsGba, error) && error.find("invalid") != std::string::npos);

    const auto good = Read(directory / "good-solid.7z");
    const auto accepts_nes = [](std::string_view name) { return name.ends_with(".nes"); };
    assert(!Nightshade::Systems::Extract7zRom(good, accepts_nes, error) && error.find("no game supported") != std::string::npos);
    std::cout << "7z ROMs: solid/non-solid, UTF-16 names, metadata exclusion, membership, integrity, unsupported encryption and bounds PASS\n";
}
