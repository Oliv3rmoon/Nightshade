// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "directory_fd.h"
#include "param_sfo.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cstring>
#include <filesystem>

namespace Nightshade::Systems::HomebrewPs2 {
inline constexpr std::size_t kMaxElfBytes = 8u << 20;

namespace Detail {
constexpr std::size_t kHeader = 52, kProgram = 32, kSection = 40, kSymbol = 16;
constexpr std::size_t kMaxPrograms = 32, kMaxSections = 256;
constexpr std::size_t kMaxSymbolBytes = 1u << 20;
constexpr std::uint32_t kMainRamStart = 0x00100000, kMainRamEnd = 0x02000000;
constexpr std::uint32_t kLoad = 1, kMipsRegInfo = 0x70000000, kMipsAbiFlags = 0x70000003, kGnuStack = 0x6474e551;
constexpr std::uint32_t kSymbolTable = 2, kStringTable = 3, kNoBits = 8;
constexpr std::uint32_t kExecutable = 1, kAlloc = 2;

inline bool Fits(std::size_t start, std::size_t length, std::size_t end) {
    return start <= end && length <= end - start;
}
inline std::uint32_t Word(std::span<const std::uint8_t> data, std::size_t at, std::size_t size = 4) {
    return ParamSfo::Little(data.subspan(at, size));
}
inline bool Aligned(std::uint32_t alignment) {
    return alignment <= 1 || (std::has_single_bit(alignment) && alignment <= kMainRamEnd);
}
struct Program {
    std::uint32_t type, offset, address, file_size, memory_size;

    bool Contains(std::uint32_t at, std::uint32_t size) const {
        return type == kLoad && at >= address && Fits(at - address, size, memory_size);
    }
    bool ContainsFile(std::uint32_t at, std::uint32_t file, std::uint32_t size) const {
        return Contains(at, size) && Fits(at - address, size, file_size) && file == offset + at - address;
    }
};
struct Section {
    std::uint32_t name, type, offset, size, link, info, entry_size;
};

template <class ReadAt>
bool Sections(std::size_t start, std::size_t count, std::size_t names_index, std::size_t file_size,
              std::size_t programs_end, std::span<const Program> programs, const ReadAt& read) {
    std::array<Section, kMaxSections> sections{};
    const auto end = start + count * kSection;
    for (std::size_t i = 0; i < count; ++i) {
        std::array<std::uint8_t, kSection> entry{};
        if (!read(start + i * kSection, entry)) return false;
        if (i == 0) {
            if (std::any_of(entry.begin(), entry.end(), [](auto byte) { return byte != 0; })) return false;
            continue;
        }
        const auto flags = Word(entry, 8), address = Word(entry, 12), alignment = Word(entry, 32);
        const Section section{Word(entry, 0), Word(entry, 4), Word(entry, 16), Word(entry, 20),
                              Word(entry, 24), Word(entry, 28), Word(entry, 36)};
        if (!section.type || section.link >= count || !Aligned(alignment) ||
            !Fits(section.offset, section.type == kNoBits ? 0 : section.size, file_size)) return false;
        if (section.size && section.type != kNoBits &&
            (section.offset < programs_end || (section.offset < end && start < section.offset + section.size))) return false;
        if (section.size && (flags & kAlloc)) {
            const auto matches = [&](const Program& program) {
                return section.type == kNoBits ? program.Contains(address, section.size) :
                    program.ContainsFile(address, section.offset, section.size);
            };
            if (std::none_of(programs.begin(), programs.end(), matches)) return false;
        }
        sections[i] = section;
    }
    const auto string_table = [&](const Section& section) {
        std::array<std::uint8_t, 1> byte{};
        return section.type == kStringTable && section.size &&
            read(section.offset, byte) && byte[0] == 0 &&
            read(section.offset + section.size - 1, byte) && byte[0] == 0;
    };
    const auto& names = sections[names_index];
    if (!string_table(names)) return false;
    // Bound section and symbol names before any downstream string lookup.
    std::array<std::uint8_t, 4096> symbols{};
    std::size_t symbol_budget = kMaxSymbolBytes;
    for (const auto& section : std::span(sections).first(count)) {
        if (section.name >= names.size) return false;
        constexpr std::array<std::uint8_t, 8> symtab_name{'.', 's', 'y', 'm', 't', 'a', 'b', 0};
        if (Fits(section.name, symtab_name.size(), names.size)) {
            std::array<std::uint8_t, symtab_name.size()> name{};
            if (!read(names.offset + section.name, name)) return false;
            if (name == symtab_name && section.type != kSymbolTable) return false;
        }
        if (section.type != kSymbolTable) continue;
        const auto& strings = sections[section.link];
        if (section.size > symbol_budget || !string_table(strings) || section.offset % 4 || section.entry_size != kSymbol ||
            section.size % kSymbol || section.info > section.size / kSymbol) return false;
        symbol_budget -= section.size;
        for (std::size_t at = 0; at < section.size;) {
            auto batch = std::span(symbols).first(std::min(symbols.size(), section.size - at));
            if (!read(section.offset + at, batch)) return false;
            for (std::size_t record = 0; record < batch.size(); record += kSymbol)
                if (Word(batch, record) >= strings.size) return false;
            at += batch.size();
        }
    }
    return true;
}

template <class ReadAt>
bool Validate(std::size_t size, const ReadAt& read) {
    if (size < kHeader || size > kMaxElfBytes) return false;
    std::array<std::uint8_t, kHeader> header{};
    constexpr std::array<std::uint8_t, 7> magic{0x7f, 'E', 'L', 'F', 1, 1, 1};
    if (!read(0, header) || !std::equal(magic.begin(), magic.end(), header.begin()) ||
        header[7] != 0 || header[8] > 1 || Word(header, 16, 2) != 2 || Word(header, 18, 2) != 8 ||
        Word(header, 20) != 1 || (Word(header, 36) & 0x00ff0000u) != 0x00920000u ||
        Word(header, 40, 2) != kHeader || Word(header, 42, 2) != kProgram) return false;
    const auto entry = Word(header, 24), programs_start = Word(header, 28), count = Word(header, 44, 2);
    if (entry % 4 || !count || count > kMaxPrograms || programs_start < kHeader || programs_start % 4 ||
        !Fits(programs_start, count * kProgram, size)) return false;
    const auto programs_end = programs_start + count * kProgram;
    const auto sections_start = Word(header, 32), section_count = Word(header, 48, 2);
    const auto section_size = Word(header, 46, 2), names = Word(header, 50, 2);
    if (sections_start ? (sections_start < programs_end || sections_start % 4 || section_size != kSection ||
        !section_count || section_count > kMaxSections || !names || names >= section_count ||
        !Fits(sections_start, section_count * kSection, size)) :
        (section_count || names || (section_size && section_size != kSection))) return false;
    const auto sections_end = sections_start + section_count * kSection;

    std::array<Program, kMaxPrograms> programs{};
    std::uint32_t last_address = kMainRamStart;
    bool executable_entry = false;
    for (std::size_t i = 0; i < count; ++i) {
        std::array<std::uint8_t, kProgram> record{};
        if (!read(programs_start + i * kProgram, record)) return false;
        const Program program{Word(record, 0), Word(record, 4), Word(record, 8), Word(record, 16), Word(record, 20)};
        if (program.type == 0 || program.type == kGnuStack) {
            if (program.file_size || program.memory_size) return false;
            continue;
        }
        const auto physical = Word(record, 12), flags = Word(record, 24), alignment = Word(record, 28);
        if (program.type != kLoad && program.type != kMipsAbiFlags && program.type != kMipsRegInfo) return false;
        if (!program.memory_size || program.file_size > program.memory_size ||
            (physical && physical != program.address) || (flags & ~7u) || !Aligned(alignment) ||
            (alignment > 1 && program.offset % alignment != program.address % alignment) ||
            program.address < kMainRamStart || !Fits(program.address, program.memory_size, kMainRamEnd) ||
            !Fits(program.offset, program.file_size, size)) return false;
        if (program.file_size && (program.offset < programs_end ||
            (sections_start && program.offset < sections_end && sections_start < program.offset + program.file_size))) return false;
        programs[i] = program;
        if (program.type == kLoad) {
            if (program.address < last_address) return false;
            last_address = program.address + program.memory_size;
            if ((flags & kExecutable) && entry >= program.address && Fits(entry - program.address, 4, program.file_size))
                executable_entry = true;
        }
    }
    if (!executable_entry) return false;
    const auto used = std::span(programs).first(count);
    for (const auto& program : used) {
        if (program.type != kMipsAbiFlags && program.type != kMipsRegInfo) continue;
        // PS2SDK metadata can share a load segment. It must describe the same backed bytes.
        if (program.file_size != 24 || program.memory_size != 24 ||
            std::none_of(used.begin(), used.end(), [&](const Program& load) {
                return load.ContainsFile(program.address, program.offset, program.file_size);
            })) return false;
    }
    return !sections_start || Sections(sections_start, section_count, names, size, programs_end, used, read);
}
} // namespace Detail

inline bool IsElf(std::span<const std::uint8_t> bytes) {
    return Detail::Validate(bytes.size(), [&](std::size_t at, std::span<std::uint8_t> out) {
        if (!Detail::Fits(at, out.size(), bytes.size())) return false;
        std::memcpy(out.data(), bytes.data() + at, out.size());
        return true;
    });
}

inline bool IsElfFile(const std::filesystem::path& path) {
    struct Close { int fd; ~Close() { if (fd >= 0) ::close(fd); } };
    int error = 0;
    const Close directory{OpenDirectoryNoLinks(path.parent_path().string(), error, DirectoryRootAliases::darwin_temporary)};
    if (directory.fd < 0) return false;
    const Close file{::openat(directory.fd, path.filename().c_str(), O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC)};
    struct stat info{};
    if (file.fd < 0 || ::fstat(file.fd, &info) || !S_ISREG(info.st_mode) || info.st_size < 0 ||
        static_cast<std::uintmax_t>(info.st_size) > kMaxElfBytes) return false;
    const auto size = static_cast<std::size_t>(info.st_size);
    const bool valid = Detail::Validate(size, [&](std::size_t at, std::span<std::uint8_t> out) {
        if (!Detail::Fits(at, out.size(), size)) return false;
        while (!out.empty()) {
            const auto count = ::pread(file.fd, out.data(), out.size(), static_cast<off_t>(at));
            if (count < 0 && errno == EINTR) continue;
            if (count <= 0) return false;
            at += static_cast<std::size_t>(count);
            out = out.subspan(static_cast<std::size_t>(count));
        }
        return true;
    });
    struct stat after{};
    return valid && ::fstat(file.fd, &after) == 0 && after.st_size == info.st_size &&
           after.st_mtime == info.st_mtime && after.st_ctime == info.st_ctime;
}
} // namespace Nightshade::Systems::HomebrewPs2
