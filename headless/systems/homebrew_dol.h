// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fcntl.h>
#include <span>
#include <sys/stat.h>
#include <unistd.h>

namespace Nightshade::Systems::HomebrewDol {

inline constexpr std::size_t kHeaderSize = 0x100;
inline constexpr std::size_t kMaxDolBytes = 16u << 20;
enum class Console { invalid, gamecube, wii };

template<class ReadAt>
Console Identify(std::span<const std::uint8_t> header, std::size_t file_size, ReadAt&& read_at) {
    constexpr std::size_t text_count = 7, section_count = 18;
    if (header.size() < kHeaderSize || file_size < kHeaderSize || file_size > kMaxDolBytes) return Console::invalid;
    const auto read_word = [](std::span<const std::uint8_t> bytes, std::size_t at) {
        std::uint32_t word = 0;
        for (const auto byte : bytes.subspan(at, 4)) word = (word << 8) | byte;
        return word;
    };
    bool needs_mem2 = false;
    const auto in_ram = [&](std::uint32_t address, std::uint32_t size) {
        if (address >= 0x80003100u && address < 0x81800000u && size <= 0x81800000u - address) return true;
        if (address < 0x90000000u || address >= 0x94000000u || size > 0x94000000u - address) return false;
        needs_mem2 = true;
        return true;
    };
    const auto overlaps = [](std::uint32_t a, std::uint32_t size_a, std::uint32_t b, std::uint32_t size_b) {
        return a < b + size_b && b < a + size_a;
    };
    const auto bss = read_word(header, 0xd8), bss_size = read_word(header, 0xdc), entry = read_word(header, 0xe0);
    if (entry % 4 || (bss_size && !in_ram(bss, bss_size))) return Console::invalid;
    struct Region { std::uint32_t offset, address, size; bool text; };
    std::array<Region, section_count> regions{};
    std::size_t loaded = 0;
    bool found_entry = false;
    for (std::size_t i = 0; i < section_count; ++i) {
        const auto offset = read_word(header, 4 * i);
        const auto address = read_word(header, 4 * (section_count + i));
        const auto size = read_word(header, 4 * (2 * section_count + i));
        if (!size) continue;
        if (offset < kHeaderSize || offset > file_size || size > file_size - offset ||
            (i < text_count && (address % 4 || size % 4))) return Console::invalid;
        // Dolphin loads the complete blocks transferred by the DOL loader.
        const auto padded_size = (size + 31u) & ~31u;
        if (padded_size > file_size - offset || !in_ram(address, padded_size) ||
            (bss_size && overlaps(address, padded_size, bss, bss_size))) return Console::invalid;
        // Restrict this path to standalone homebrew, excluding Espresso boot images.
        if (i == text_count && address == 0x81330000u) {
            std::array<std::uint8_t, 4> magic;
            if (!read_at(offset, magic) || read_word(magic, 0) == 0xefa282d9u) return Console::invalid;
        }
        for (std::size_t j = 0; j < loaded; ++j) {
            const auto& region = regions[j];
            if (overlaps(offset, padded_size, region.offset, region.size) ||
                overlaps(address, padded_size, region.address, region.size)) return Console::invalid;
        }
        regions[loaded++] = {offset, address, padded_size, i < text_count};
        if (i < text_count && entry >= address && entry - address < size) found_entry = true;
    }
    if (!found_entry) return Console::invalid;

    // DOLs have no platform field. The assessed Dolphin release recognizes Wii
    // startup code by a PowerPC write to HID4 in one of these text sections.
    std::array<std::uint8_t, 4096> buffer;
    for (std::size_t i = 0; i < loaded && regions[i].text; ++i) {
        const auto& region = regions[i];
        for (std::size_t at = 0; at < region.size;) {
            const auto chunk = std::span(buffer).first(std::min(buffer.size(), region.size - at));
            if (!read_at(region.offset + at, chunk)) return Console::invalid;
            for (std::size_t word = 0; word < chunk.size(); word += 4) {
                if ((read_word(chunk, word) & 0xfc1fffffu) == 0x7c13fba6u) return Console::wii;
            }
            at += chunk.size();
        }
    }
    return needs_mem2 ? Console::invalid : Console::gamecube;
}

inline Console Identify(std::span<const std::uint8_t> bytes) {
    return Identify(bytes, bytes.size(), [&](std::size_t at, std::span<std::uint8_t> out) {
        std::memcpy(out.data(), bytes.data() + at, out.size());
        return true;
    });
}

inline Console IdentifyFile(const std::filesystem::path& path) {
    const int fd = ::open(path.c_str(), O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) return Console::invalid;
    struct Close { int fd; ~Close() { ::close(fd); } } file{fd};
    struct stat status{};
    if (::fstat(file.fd, &status) != 0 || !S_ISREG(status.st_mode) || status.st_size < 0 ||
        static_cast<std::uintmax_t>(status.st_size) > kMaxDolBytes) return Console::invalid;
    const auto read_at = [&](std::size_t at, std::span<std::uint8_t> out) {
        while (!out.empty()) {
            const auto count = ::pread(file.fd, out.data(), out.size(), static_cast<off_t>(at));
            if (count < 0 && errno == EINTR) continue;
            if (count <= 0) return false;
            at += static_cast<std::size_t>(count);
            out = out.subspan(static_cast<std::size_t>(count));
        }
        return true;
    };
    std::array<std::uint8_t, kHeaderSize> header;
    if (!read_at(0, header)) return Console::invalid;
    return Identify(header, static_cast<std::size_t>(status.st_size), read_at);
}

} // namespace Nightshade::Systems::HomebrewDol
