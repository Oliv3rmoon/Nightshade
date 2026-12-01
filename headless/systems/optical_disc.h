// SPDX-License-Identifier: GPL-3.0-or-later
// Disc-header offsets and magic checks adapted from PlayTendoh (premohq and contributors),
// port/retro/library.cpp at 404d32e20a9d418aecf64cfe1038e067ba2bb421.
#pragma once

#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace Nightshade::Systems {

enum class OpticalDisc { unknown, gamecube, wii };

// Identify the console from the public disc header. Formats without a directly
// readable header retain the library's extension-based behavior.
inline OpticalDisc ProbeOpticalDisc(const std::filesystem::path& path) {
    auto extension = path.extension().string();
    for (char& c : extension) if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    const bool raw = extension == ".iso" || extension == ".gcm";
    const bool wia = extension == ".wia";
    const bool rvz = extension == ".rvz";
    const bool ciso = extension == ".ciso";
    if (!raw && !wia && !rvz && !ciso) return OpticalDisc::unknown;

    const int fd = ::open(path.c_str(), O_RDONLY | O_NOFOLLOW | O_NONBLOCK);
    if (fd < 0) return OpticalDisc::unknown;
    struct Close { int fd; ~Close() { ::close(fd); } } close{fd};
    struct stat info{};
    if (::fstat(fd, &info) || !S_ISREG(info.st_mode)) return OpticalDisc::unknown;

    const auto read_at = [&](auto& bytes, off_t offset) {
        for (std::size_t done = 0; done < bytes.size();) {
            const auto size = ::pread(fd, bytes.data() + done, bytes.size() - done,
                                      offset + static_cast<off_t>(done));
            if (size < 0 && errno == EINTR) continue;
            if (size <= 0) return false;
            done += static_cast<std::size_t>(size);
        }
        return true;
    };

    std::array<std::uint8_t, 0x20> header{};
    off_t offset = 0;
    if (wia || rvz) {
        std::array<std::uint8_t, 4> signature{};
        const std::array<std::uint8_t, 4> expected = wia
            ? std::array<std::uint8_t, 4>{'W', 'I', 'A', 1}
            : std::array<std::uint8_t, 4>{'R', 'V', 'Z', 1};
        if (!read_at(signature, 0) || signature != expected) return OpticalDisc::unknown;
        offset = 0x58;
    } else if (ciso) {
        std::array<std::uint8_t, 9> container{};
        if (!read_at(container, 0) || container[0] != 'C' || container[1] != 'I' ||
            container[2] != 'S' || container[3] != 'O') return OpticalDisc::unknown;
        const auto block_size = std::uint32_t{container[4]} | (std::uint32_t{container[5]} << 8) |
                                (std::uint32_t{container[6]} << 16) | (std::uint32_t{container[7]} << 24);
        // The first payload block contains the disc header only if virtual block zero is present.
        if (block_size < header.size() || container[8] != 1) return OpticalDisc::unknown;
        offset = 0x8000;
    }
    if (!read_at(header, offset)) return OpticalDisc::unknown;
    if (header[0x18] == 0x5d && header[0x19] == 0x1c && header[0x1a] == 0x9e && header[0x1b] == 0xa3)
        return OpticalDisc::wii;
    if (header[0x1c] == 0xc2 && header[0x1d] == 0x33 && header[0x1e] == 0x9f && header[0x1f] == 0x3d)
        return OpticalDisc::gamecube;
    return OpticalDisc::unknown;
}

} // namespace Nightshade::Systems
