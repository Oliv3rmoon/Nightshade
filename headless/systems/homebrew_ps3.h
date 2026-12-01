// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "directory_fd.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <filesystem>
#include <span>

namespace Nightshade::Systems::HomebrewPs3 {

inline constexpr std::size_t kMaxElfBytes = 16u << 20;

inline bool IsElfFile(const std::filesystem::path& path) {
    struct File { int fd; ~File() { if (fd >= 0) ::close(fd); } };
    int error = 0;
    const File parent{OpenDirectoryNoLinks(path.parent_path().native(), error)};
    if (parent.fd < 0) return false;
    const File file{::openat(parent.fd, path.filename().c_str(), O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC)};
    struct stat info{};
    if (file.fd < 0 || ::fstat(file.fd, &info) != 0 || !S_ISREG(info.st_mode) || info.st_size < 64 ||
        static_cast<std::uintmax_t>(info.st_size) > kMaxElfBytes) return false;
    const auto size = static_cast<std::uint64_t>(info.st_size);
    const auto fits = [](std::uint64_t start, std::uint64_t length, std::uint64_t end) {
        return start <= end && length <= end - start;
    };
    const auto read = [&](std::uint64_t at, std::span<std::uint8_t> bytes) {
        if (!fits(at, bytes.size(), size)) return false;
        while (!bytes.empty()) {
            const auto count = ::pread(file.fd, bytes.data(), bytes.size(), static_cast<off_t>(at));
            if (count < 0 && errno == EINTR) continue;
            if (count <= 0) return false;
            at += static_cast<std::uint64_t>(count);
            bytes = bytes.subspan(static_cast<std::size_t>(count));
        }
        return true;
    };
    const auto be = [](std::span<const std::uint8_t> bytes, std::size_t offset, std::size_t count) {
        std::uint64_t word = 0;
        for (const auto byte : bytes.subspan(offset, count)) word = (word << 8) | byte;
        return word;
    };

    std::array<std::uint8_t, 64> header;
    constexpr std::array<std::uint8_t, 7> elf64_powerpc{0x7f, 'E', 'L', 'F', 2, 2, 1};
    if (!read(0, header) || !std::equal(elf64_powerpc.begin(), elf64_powerpc.end(), header.begin()) ||
        (header[7] != 0 && header[7] != 0x66) || be(header, 16, 2) != 2 || be(header, 18, 2) != 21 ||
        be(header, 20, 4) != 1 || be(header, 52, 2) != header.size() || be(header, 54, 2) != 56) return false;
    const auto entry = be(header, 24, 8), programs = be(header, 32, 8), program_count = be(header, 56, 2);
    const auto sections = be(header, 40, 8), section_count = be(header, 60, 2);
    if (!entry || entry % 4 || programs < header.size() || !program_count || program_count > 32 ||
        !fits(programs, 56 * program_count, size) ||
        (sections && (be(header, 58, 2) != 64 || !section_count || section_count > 256 ||
                      !fits(sections, 64 * section_count, size)))) return false;

    struct Load { std::uint64_t address, length; bool code; };
    std::array<Load, 32> loads;
    std::size_t loaded = 0;
    bool parameters = false;
    std::uint64_t start = 0;
    for (std::uint64_t i = 0; i < program_count; ++i) {
        std::array<std::uint8_t, 56> segment;
        if (!read(programs + 56 * i, segment)) return false;
        const auto kind = be(segment, 0, 4), offset = be(segment, 8, 8), address = be(segment, 16, 8);
        const auto bytes = be(segment, 32, 8), memory = be(segment, 40, 8);
        if (!fits(offset, bytes, size) || bytes > memory) return false;
        if (kind == 0x60000001u) {
            std::array<std::uint8_t, 8> param;
            if (parameters || bytes < 32 || !read(offset, param) || be(param, 0, 4) != 32 ||
                be(param, 4, 4) != 0x13bcc5f6u) return false;
            parameters = true;
        }
        if (kind != 1 || !memory) continue;
        if (!address || !fits(address, memory, 0x40000000)) return false;
        loads[loaded++] = {address, bytes, (be(segment, 4, 4) & 1) != 0};
        if (entry >= address && fits(entry - address, 8, bytes)) {
            // A PS3 PPU ELF entry points to a big-endian code and TOC pair.
            std::array<std::uint8_t, 8> descriptor;
            if (start || !read(offset + (entry - address), descriptor)) return false;
            start = be(descriptor, 0, 4);
            if (!start || start % 4) return false;
        }
    }
    return parameters && start && std::any_of(loads.begin(), loads.begin() + loaded, [&](const Load& load) {
        return load.code && start >= load.address && fits(start - load.address, 4, load.length);
    });
}

} // namespace Nightshade::Systems::HomebrewPs3
