// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fcntl.h>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

namespace Nightshade::Systems {
namespace Homebrew3dsDetail {

inline constexpr std::size_t kShortTitleSize = 0x80;

inline std::uint16_t U16(const std::uint8_t* data) {
    return data[0] | std::uint16_t{data[1]} << 8;
}

inline std::uint32_t U32(const std::uint8_t* data) {
    return std::uint32_t{U16(data)} | std::uint32_t{U16(data + 2)} << 16;
}

// SMDH short titles are padded UTF-16LE. A malformed title leaves the next language available.
inline std::string ShortTitle(const std::uint8_t* data) {
    std::string text;
    for (std::size_t i = 0; i < kShortTitleSize; i += 2) {
        std::uint32_t code = U16(data + i);
        if (code == 0) break;
        if (code >= 0xd800 && code < 0xdc00) {
            if (i + 2 == kShortTitleSize) return {};
            const std::uint32_t low = U16(data + i + 2);
            if (low < 0xdc00 || low >= 0xe000) return {};
            code = 0x10000 + ((code - 0xd800) << 10) + (low - 0xdc00);
            i += 2;
        } else if (code >= 0xdc00 && code < 0xe000) {
            return {};
        }
        if (code < 0x20 || (code >= 0x7f && code <= 0x9f)) code = ' ';
        if (code < 0x80)
            text += static_cast<char>(code);
        else if (code < 0x800)
            text += {static_cast<char>(0xc0 | code >> 6), static_cast<char>(0x80 | (code & 0x3f))};
        else if (code < 0x10000)
            text += {static_cast<char>(0xe0 | code >> 12), static_cast<char>(0x80 | (code >> 6 & 0x3f)),
                     static_cast<char>(0x80 | (code & 0x3f))};
        else
            text += {static_cast<char>(0xf0 | code >> 18), static_cast<char>(0x80 | (code >> 12 & 0x3f)),
                     static_cast<char>(0x80 | (code >> 6 & 0x3f)), static_cast<char>(0x80 | (code & 0x3f))};
    }
    while (!text.empty() && text.back() == ' ') text.pop_back();
    return text;
}

} // namespace Homebrew3dsDetail

// Read the optional SMDH display name from a plain 3DSX file.
inline std::string Read3dsxShortTitle(const std::filesystem::path& path) {
    const int fd = ::open(path.c_str(), O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) return {};
    struct Close { int fd; ~Close() { ::close(fd); } } close{fd};
    struct stat info{};
    if (::fstat(fd, &info) || !S_ISREG(info.st_mode) || info.st_size < 0) return {};
    const auto file_size = static_cast<std::uint64_t>(info.st_size);
    const auto read_at = [&](auto& bytes, std::uint64_t offset) {
        if (offset > file_size || bytes.size() > file_size - offset) return false;
        for (std::size_t done = 0; done < bytes.size();) {
            const auto count = ::pread(fd, bytes.data() + done, bytes.size() - done,
                                       static_cast<off_t>(offset + done));
            if (count < 0 && errno == EINTR) continue;
            if (count <= 0) return false;
            done += static_cast<std::size_t>(count);
        }
        return true;
    };

    using Homebrew3dsDetail::U16;
    using Homebrew3dsDetail::U32;
    std::array<std::uint8_t, 0x2c> header{};
    if (!read_at(header, 0) || std::memcmp(header.data(), "3DSX", 4)) return {};
    const auto header_size = U16(header.data() + 4);
    const auto offset = U32(header.data() + 0x20);
    const auto size = U32(header.data() + 0x24);
    constexpr std::size_t smdh_size = 0x36c0;
    if (header_size < header.size() || offset < header_size || size < smdh_size ||
        offset > file_size || size > file_size - offset) return {};

    constexpr std::array languages{1u, 0u, 2u, 3u, 4u, 5u, 6u, 7u, 8u, 9u, 10u, 11u};
    constexpr std::size_t table_offset = 8, entry_size = 0x200;
    constexpr auto names_size = table_offset + (languages.size() - 1) * entry_size + Homebrew3dsDetail::kShortTitleSize;
    std::array<std::uint8_t, names_size> smdh{};
    if (!read_at(smdh, offset) || std::memcmp(smdh.data(), "SMDH", 4)) return {};
    for (const auto language : languages) {
        auto title = Homebrew3dsDetail::ShortTitle(smdh.data() + table_offset + language * entry_size);
        if (!title.empty()) return title;
    }
    return {};
}

} // namespace Nightshade::Systems
