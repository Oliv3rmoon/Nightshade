// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#include "rom_archive.h"

#include "miniz/miniz.h"

#include <algorithm>
#include <cassert>
#include <iostream>
#include <string>
#include <vector>

namespace {
using Bytes = std::vector<std::uint8_t>;
struct Member {
    std::string path;
    std::string contents;
    unsigned compression = MZ_DEFAULT_LEVEL;
};

Bytes Archive(const std::vector<Member>& members) {
    mz_zip_archive writer{};
    assert(mz_zip_writer_init_heap(&writer, 0, 0));
    for (const auto& member : members)
        assert(mz_zip_writer_add_mem(&writer, member.path.c_str(), member.contents.data(),
                                     member.contents.size(), member.compression));
    void* buffer = nullptr;
    std::size_t size = 0;
    assert(mz_zip_writer_finalize_heap_archive(&writer, &buffer, &size));
    assert(mz_zip_writer_end(&writer));
    const auto data = static_cast<const std::uint8_t*>(buffer);
    Bytes result(data, data + size);
    mz_free(buffer);
    return result;
}

std::size_t DirectoryOffset(const Bytes& zip) {
    mz_zip_archive reader{};
    assert(mz_zip_reader_init_mem(&reader, zip.data(), zip.size(), 0));
    const auto offset = reader.m_central_directory_file_ofs;
    assert(mz_zip_reader_end(&reader));
    assert(offset < zip.size());
    return static_cast<std::size_t>(offset);
}

bool Accepts(std::string_view name) {
    return name.ends_with(".gb") || name.ends_with(".GBC");
}
} // namespace

int main() {
    using Nightshade::Systems::ExtractZipRom;
    std::string error = "stale error";
    std::string payload(160 * 1024, 'a');
    std::uint32_t noise = 1;
    for (std::size_t i = 0; i < payload.size() / 2; ++i) {
        noise = noise * 1664525u + 1013904223u;
        payload[i] = static_cast<char>(noise >> 24);
    }
    const auto compressed = Archive({
        {"Cartridges/", ""}, {"Cartridges/Pocket.GBC", payload}, {"__MACOSX/._Pocket.GBC", "metadata"},
        {"Cartridges/.hidden.gb", "metadata"}, {"README.txt", "Use the real game"},
    });
    assert(compressed.size() > MZ_ZIP_MAX_IO_BUF_SIZE && compressed.size() < payload.size());
    const auto extracted = ExtractZipRom(compressed, Accepts, error);
    assert(extracted && extracted->filename == "Pocket.GBC" &&
           extracted->member_path == "Cartridges/Pocket.GBC" && error.empty());
    assert(std::equal(extracted->bytes.begin(), extracted->bytes.end(), payload.begin(), payload.end(),
                      [](std::uint8_t byte, char expected) { return byte == static_cast<std::uint8_t>(expected); }));

    const auto refuse = [&](const Bytes& archive, const char* message) {
        error.clear();
        assert(!ExtractZipRom(archive, Accepts, error));
        assert(error.find(message) != std::string::npos);
    };
    refuse({}, "empty");
    refuse({1, 2, 3, 4}, "invalid");
    refuse(Archive({{"README.txt", "notes"}, {"__MACOSX/Hidden.gb", "metadata"}}), "no game");
    refuse(Archive({{"A/Pocket.gb", payload}, {"B/Pocket.gb", payload}}), "multiple supported games");
    refuse(Archive({{"Empty.gb", ""}}), "game is empty");
    refuse(Archive({{"../Pocket.gb", payload}}), "unsafe game entry");

    std::vector<Member> too_many{{"Pocket.gb", payload}};
    for (unsigned i = 0; i < 256; ++i)
        too_many.push_back({"notes/" + std::to_string(i) + ".txt", "extra"});
    refuse(Archive(too_many), "more than 256 entries");

    const std::string name = "Pocket.gb";
    const auto baseline = Archive({{name, "uncompressed ROM", 0}});
    const auto central = DirectoryOffset(baseline);
    const auto stored = ExtractZipRom(baseline, Accepts, error);
    assert(stored && std::string(stored->bytes.begin(), stored->bytes.end()) == "uncompressed ROM");

    auto corrupt = baseline;
    corrupt.at(30 + name.size()) ^= 1; // damage one stored data byte, without changing the declared CRC
    refuse(corrupt, "checksum");

    auto unsupported = baseline;
    unsupported.at(8) = 12; // local compression method
    unsupported.at(central + 10) = 12; // central compression method
    refuse(unsupported, "unsupported compression");

    auto encrypted = baseline;
    encrypted.at(6) |= 1; // local encryption flag
    encrypted.at(central + 8) |= 1; // central encryption flag
    refuse(encrypted, "encrypted");
    auto inconsistent = baseline;
    inconsistent.at(6) |= 1;
    refuse(inconsistent, "inconsistent");

    auto special = baseline;
    special.at(central + 41) = 0xa0; // file mode marks a Unix symbolic link
    refuse(special, "unsafe game entry");

    auto oversized = Archive({{name, payload}});
    const auto deflated_central = DirectoryOffset(oversized);
    oversized.at(deflated_central + 27) = 0x10; // declaration of more than 128 MiB of ROM data
    refuse(oversized, "larger than 128 MiB");

    std::cout << "PASS: bounded ZIP ROM selection, metadata, safe names, format checks and CRC\n";
}
