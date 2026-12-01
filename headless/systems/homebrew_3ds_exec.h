// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "homebrew_3ds.h"

#include <optional>
#include <span>

namespace Nightshade::Systems {

struct Homebrew3dsSegment {
    std::span<const std::uint8_t> initialized_bytes;
    std::array<std::span<const std::uint8_t>, 2> relocation_tables;
    std::uint32_t memory_offset = 0;
    std::uint32_t memory_size = 0;
};

struct Homebrew3dsExecutable {
    std::array<Homebrew3dsSegment, 3> segments;
    std::uint32_t mapped_size = 0;
};

inline constexpr std::size_t kMaxHomebrew3dsFileSize = 32u << 20;
inline constexpr std::uint32_t kMaxHomebrew3dsImageSize = 64u << 20;

// The result borrows the caller's immutable, already-read file bytes. Its
// segment offsets describe the bounded ARM program image, not host addresses.
inline std::optional<Homebrew3dsExecutable> InspectHomebrew3dsExecutable(
    std::span<const std::uint8_t> file) {
    using Homebrew3dsDetail::U16;
    using Homebrew3dsDetail::U32;
    constexpr std::size_t base_header = 0x20, extended_header = 0x2c;
    constexpr std::size_t segment_count = 3, relocation_types = 2, reloc_word_size = 4;
    constexpr std::size_t max_reloc_work = 1u << 20;
    constexpr std::uint32_t page_size = 0x1000;
    if (file.size() < base_header || file.size() > kMaxHomebrew3dsFileSize ||
        std::memcmp(file.data(), "3DSX", 4)) return std::nullopt;

    const auto* header = file.data();
    const std::size_t header_size = U16(header + 4);
    const std::size_t relocation_header_size = U16(header + 6);
    if ((header_size != base_header && header_size != extended_header) ||
        relocation_header_size != relocation_types * sizeof(std::uint32_t) ||
        U32(header + 8) || U32(header + 12) ||
        file.size() < header_size + segment_count * relocation_header_size)
        return std::nullopt;

    const std::array<std::uint32_t, segment_count> memory_sizes{
        U32(header + 0x10), U32(header + 0x14), U32(header + 0x18)};
    const auto bss_size = U32(header + 0x1c);
    if (memory_sizes[0] < 4 || memory_sizes[0] % 4 || bss_size > memory_sizes[2])
        return std::nullopt;

    const auto smdh_offset = header_size == extended_header ? U32(header + 0x20) : 0;
    const auto smdh_size = header_size == extended_header ? U32(header + 0x24) : 0;
    const auto romfs_offset = header_size == extended_header ? U32(header + 0x28) : 0;
    // This initial input contract supports a self-contained program and optional SMDH.
    if (romfs_offset || bool(smdh_offset) != bool(smdh_size)) return std::nullopt;
    if (smdh_offset && (smdh_size < 0x36c0 || smdh_offset > file.size() ||
        smdh_size != file.size() - smdh_offset ||
        std::memcmp(file.data() + smdh_offset, "SMDH", 4))) return std::nullopt;
    const std::size_t executable_end = smdh_offset ? smdh_offset : file.size();

    Homebrew3dsExecutable executable{};
    std::size_t cursor = header_size + segment_count * relocation_header_size;
    if (cursor > executable_end) return std::nullopt;
    for (std::size_t index = 0; index < segment_count; ++index) {
        const auto size = memory_sizes[index];
        const auto initialized_size = size - (index == 2 ? bss_size : 0);
        if (size > kMaxHomebrew3dsImageSize || initialized_size > executable_end - cursor)
            return std::nullopt;
        const auto mapped_size = (size + page_size - 1) & ~(page_size - 1);
        if (mapped_size > kMaxHomebrew3dsImageSize - executable.mapped_size)
            return std::nullopt;
        executable.segments[index] = {
            file.subspan(cursor, initialized_size), {}, executable.mapped_size, size};
        executable.mapped_size += mapped_size;
        cursor += initialized_size;
    }

    std::size_t relocation_work = 0;
    for (std::size_t index = 0; index < segment_count; ++index) {
        auto& segment = executable.segments[index];
        const auto bytes = segment.initialized_bytes;
        const auto words = bytes.size() / reloc_word_size;
        std::size_t absolute_cursor = 0, absolute_begin = 0, absolute_end = 0;
        for (std::size_t type = 0; type < relocation_types; ++type) {
            const auto count = U32(header + header_size + index * relocation_header_size +
                                   type * sizeof(std::uint32_t));
            if (count > (executable_end - cursor) / reloc_word_size ||
                count > max_reloc_work - relocation_work) return std::nullopt;
            segment.relocation_tables[type] = file.subspan(cursor, count * reloc_word_size);
            relocation_work += count;
            std::size_t position = 0;
            for (std::size_t record = 0; record < count; ++record) {
                const auto skip = U16(file.data() + cursor);
                const auto patch = U16(file.data() + cursor + 2);
                cursor += reloc_word_size;
                if (skip > words - position) return std::nullopt;
                position += skip;
                if (patch > words - position || patch > max_reloc_work - relocation_work)
                    return std::nullopt;
                relocation_work += patch;
                const auto end = position + patch;
                if (type == 1 && patch) {
                    // Both tables advance in one direction. A word modified by
                    // the absolute table must never be read by the relative one.
                    const auto absolute = segment.relocation_tables[0];
                    while (absolute_cursor < absolute.size() &&
                           (absolute_end <= position || absolute_begin == absolute_end)) {
                        absolute_begin = absolute_end + U16(absolute.data() + absolute_cursor);
                        absolute_end = absolute_begin + U16(absolute.data() + absolute_cursor + 2);
                        absolute_cursor += reloc_word_size;
                    }
                    if (absolute_begin < absolute_end && absolute_begin < end && absolute_end > position)
                        return std::nullopt;
                }
                for (; position < end; ++position) {
                    const auto address = U32(bytes.data() + position * reloc_word_size);
                    const auto subtype = address >> 28;
                    if (subtype > type || (address & 0x0fffffffu) > executable.mapped_size)
                        return std::nullopt;
                }
            }
        }
    }
    if (cursor != executable_end) return std::nullopt;
    return executable;
}

} // namespace Nightshade::Systems
