// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <cerrno>
#include <cstdint>
#include <filesystem>
#include <fcntl.h>
#include <span>
#include <sys/stat.h>
#include <unistd.h>

namespace Nightshade::Systems::HomebrewGameCube {

inline constexpr std::size_t kHeaderSize = 0x100;
inline constexpr std::size_t kMaxDolBytes = 16u << 20;

// A standalone DOL maps up to seven text and eleven data sections into GameCube MEM1.
inline bool IsDol(std::span<const std::uint8_t> header, std::size_t file_size) {
    constexpr std::size_t text_count = 7, section_count = 18;
    constexpr std::uint32_t ram_start = 0x80003100, ram_end = 0x81800000;
    if (header.size() < kHeaderSize || file_size < kHeaderSize || file_size > kMaxDolBytes) return false;
    const auto read_word = [&](std::size_t at) {
        std::uint32_t word = 0;
        for (const auto byte : header.subspan(at, 4)) word = (word << 8) | byte;
        return word;
    };
    const auto in_ram = [&](std::uint32_t address, std::uint32_t size) {
        return address >= ram_start && address < ram_end && size <= ram_end - address;
    };
    const auto overlaps = [](std::uint32_t a, std::uint32_t size_a, std::uint32_t b, std::uint32_t size_b) {
        return a < b + size_b && b < a + size_a;
    };
    const auto bss = read_word(0xd8), bss_size = read_word(0xdc), entry = read_word(0xe0);
    if (entry % 4 || (bss_size && !in_ram(bss, bss_size))) return false;
    struct Region { std::uint32_t offset, address, size; };
    std::array<Region, section_count> regions{};
    std::size_t loaded = 0;
    bool found_entry = false;
    for (std::size_t i = 0; i < section_count; ++i) {
        const auto offset = read_word(4 * i);
        const auto address = read_word(4 * (section_count + i));
        const auto size = read_word(4 * (2 * section_count + i));
        if (!size) continue;
        if (offset < kHeaderSize || offset > file_size || size > file_size - offset ||
            !in_ram(address, size) || (i < text_count && (address % 4 || size % 4)) ||
            (bss_size && overlaps(address, size, bss, bss_size))) return false;
        for (std::size_t j = 0; j < loaded; ++j) {
            const auto& region = regions[j];
            if (overlaps(offset, size, region.offset, region.size) ||
                overlaps(address, size, region.address, region.size)) return false;
        }
        regions[loaded++] = {offset, address, size};
        if (i < text_count && entry >= address && entry - address < size) found_entry = true;
    }
    return found_entry;
}

inline bool ReadDolHeader(const std::filesystem::path& path) {
    const int fd = ::open(path.c_str(), O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) return false;
    struct Close { int fd; ~Close() { ::close(fd); } } file{fd};
    struct stat status{};
    if (::fstat(file.fd, &status) != 0 || !S_ISREG(status.st_mode) || status.st_size < 0 ||
        static_cast<std::uintmax_t>(status.st_size) > kMaxDolBytes) return false;
    std::array<std::uint8_t, kHeaderSize> header;
    std::size_t received = 0;
    while (received < header.size()) {
        const auto count = ::read(file.fd, header.data() + received, header.size() - received);
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) return false;
        received += static_cast<std::size_t>(count);
    }
    return IsDol(header, static_cast<std::size_t>(status.st_size));
}

} // namespace Nightshade::Systems::HomebrewGameCube
