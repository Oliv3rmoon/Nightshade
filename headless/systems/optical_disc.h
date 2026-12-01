// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#ifndef MINIZ_NO_ZLIB_COMPATIBLE_NAMES
#define MINIZ_NO_ZLIB_COMPATIBLE_NAMES
#endif
#include "../../third_party/miniz/miniz.h"
#include <algorithm>
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

namespace Nightshade::Systems {

enum class OpticalDisc { unknown, gamecube, wii };

inline OpticalDisc IdentifyOpticalHeader(const std::array<std::uint8_t, 0x20>& header) {
    if (header[0x18] == 0x5d && header[0x19] == 0x1c && header[0x1a] == 0x9e && header[0x1b] == 0xa3)
        return OpticalDisc::wii;
    if (header[0x1c] == 0xc2 && header[0x1d] == 0x33 && header[0x1e] == 0x9f && header[0x1f] == 0x3d)
        return OpticalDisc::gamecube;
    return OpticalDisc::unknown;
}

// Identify the console from the public disc header. Formats without a directly
// readable header retain the library's extension-based behavior.
inline OpticalDisc ProbeOpticalDisc(const std::filesystem::path& path) {
    auto extension = path.extension().string();
    for (char& c : extension) if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    const bool raw = extension == ".iso" || extension == ".gcm";
    const bool wia = extension == ".wia";
    const bool rvz = extension == ".rvz";
    const bool ciso = extension == ".ciso";
    const bool gcz = extension == ".gcz";
    const bool wbfs = extension == ".wbfs";
    if (!raw && !wia && !rvz && !ciso && !gcz && !wbfs) return OpticalDisc::unknown;

    const int fd = ::open(path.c_str(), O_RDONLY | O_NOFOLLOW | O_NONBLOCK);
    if (fd < 0) return OpticalDisc::unknown;
    struct Close { int fd; ~Close() { ::close(fd); } } close{fd};
    struct stat info{};
    if (::fstat(fd, &info) || !S_ISREG(info.st_mode) || info.st_size < 0) return OpticalDisc::unknown;
    const auto file_size = static_cast<std::uint64_t>(info.st_size);

    const auto read_at = [&](auto& bytes, std::uint64_t offset) {
        if (offset > file_size || bytes.size() > file_size - offset) return false;
        for (std::size_t done = 0; done < bytes.size();) {
            const auto size = ::pread(fd, bytes.data() + done, bytes.size() - done,
                                      static_cast<off_t>(offset + done));
            if (size < 0 && errno == EINTR) continue;
            if (size <= 0) return false;
            done += static_cast<std::size_t>(size);
        }
        return true;
    };

    const auto le32 = [](const std::uint8_t* p) {
        return std::uint32_t{p[0]} | std::uint32_t{p[1]} << 8 | std::uint32_t{p[2]} << 16 | std::uint32_t{p[3]} << 24;
    };
    const auto le64 = [&](const std::uint8_t* p) {
        return std::uint64_t{le32(p)} | std::uint64_t{le32(p + 4)} << 32;
    };
    std::array<std::uint8_t, 0x20> header{};
    std::uint64_t offset = 0;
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
        const auto block_size = le32(container.data() + 4);
        // The first payload block contains the disc header only if virtual block zero is present.
        if (block_size < header.size() || container[8] != 1) return OpticalDisc::unknown;
        offset = 0x8000;
    } else if (gcz) {
        // The GCZ and WBFS block layouts are based on Porpoise-X's porpoise_disc.cpp.
        std::array<std::uint8_t, 32> container{};
        if (!read_at(container, 0) || le32(container.data()) != 0xb10bc001) return OpticalDisc::unknown;
        const auto packed_size = le64(container.data() + 8);
        const auto disc_size = le64(container.data() + 16);
        const auto block_size = le32(container.data() + 24);
        const auto blocks = le32(container.data() + 28);
        if (block_size < header.size() || disc_size < header.size() || blocks == 0 ||
            (disc_size - 1) / block_size + 1 != blocks) return OpticalDisc::unknown;
        const auto data_offset = 32 + std::uint64_t{blocks} * (8 + 4); // offsets and block hashes
        if (data_offset > file_size || packed_size > file_size - data_offset) return OpticalDisc::unknown;

        constexpr std::uint64_t stored = std::uint64_t{1} << 63;
        std::array<std::uint8_t, 8> pointer{};
        if (!read_at(pointer, 32)) return OpticalDisc::unknown;
        const auto first = le64(pointer.data());
        const auto start = first & ~stored;
        auto end = packed_size;
        if (blocks > 1) {
            if (!read_at(pointer, 40)) return OpticalDisc::unknown;
            end = le64(pointer.data()) & ~stored;
        }
        if (end > packed_size || end <= start) return OpticalDisc::unknown;
        offset = data_offset + start;
        if (first & stored) {
            if (end - start != block_size) return OpticalDisc::unknown;
        } else {
            // Bound the cost of a library probe independently of the advertised disc size.
            // Only virtual block zero is needed, and its checksum covers the stored zlib bytes.
            constexpr std::uint32_t max_probe_block = 2u << 20;
            const auto packed_bytes = end - start;
            if (block_size > max_probe_block || packed_bytes > std::uint64_t{block_size} + 64)
                return OpticalDisc::unknown;
            std::array<std::uint8_t, 4> checksum{};
            std::vector<std::uint8_t> compressed(static_cast<std::size_t>(packed_bytes));
            if (!read_at(checksum, 32 + std::uint64_t{blocks} * 8) || !read_at(compressed, offset) ||
                mz_adler32(MZ_ADLER32_INIT, compressed.data(), compressed.size()) != le32(checksum.data()))
                return OpticalDisc::unknown;
            std::vector<std::uint8_t> decoded(block_size);
            auto consumed = compressed.size();
            auto produced = decoded.size();
            tinfl_decompressor inflater{};
            tinfl_init(&inflater);
            const auto status = tinfl_decompress(&inflater, compressed.data(), &consumed, decoded.data(), decoded.data(),
                &produced, TINFL_FLAG_PARSE_ZLIB_HEADER | TINFL_FLAG_USING_NON_WRAPPING_OUTPUT_BUF);
            if (status != TINFL_STATUS_DONE || consumed != compressed.size() || produced != decoded.size())
                return OpticalDisc::unknown;
            std::copy_n(decoded.begin(), header.size(), header.begin());
            return IdentifyOpticalHeader(header);
        }
    } else if (wbfs) {
        std::array<std::uint8_t, 13> container{};
        if (!read_at(container, 0) || container[0] != 'W' || container[1] != 'B' ||
            container[2] != 'F' || container[3] != 'S') return OpticalDisc::unknown;
        const auto hd_shift = container[8], wbfs_shift = container[9];
        if (hd_shift < 9 || hd_shift > 16 || wbfs_shift < 15 || wbfs_shift > 31 ||
            wbfs_shift < hd_shift || !container[12]) return OpticalDisc::unknown;
        const auto hd_sector = std::uint64_t{1} << hd_shift;
        const auto wbfs_sector = std::uint64_t{1} << wbfs_shift;
        const auto hd_sectors = std::uint32_t{container[4]} << 24 | std::uint32_t{container[5]} << 16 |
                                std::uint32_t{container[6]} << 8 | container[7];
        // Read only the primary file, with the first slot's map entry inside the metadata cluster.
        if (hd_sectors * hd_sector != file_size || hd_sector + 0x102 > wbfs_sector) return OpticalDisc::unknown;
        std::array<std::uint8_t, 2> first{};
        if (!read_at(first, hd_sector + 0x100)) return OpticalDisc::unknown;
        const auto cluster = std::uint64_t{first[0]} << 8 | first[1];
        if (!cluster || cluster >= file_size / wbfs_sector) return OpticalDisc::unknown;
        offset = cluster * wbfs_sector;
    }
    if (!read_at(header, offset)) return OpticalDisc::unknown;
    return IdentifyOpticalHeader(header);
}

} // namespace Nightshade::Systems
