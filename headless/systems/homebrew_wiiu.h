// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "../game_name.h"
#include <algorithm>
#include <array>
#include <cerrno>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fcntl.h>
#include <optional>
#include <span>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>
#include <vector>

namespace Nightshade::Systems {
namespace HomebrewWiiU {

inline std::uint64_t BigEndian(std::span<const std::uint8_t> data) {
    std::uint64_t value = 0;
    for (const auto byte : data) value = (value << 8) | byte;
    return value;
}

// The development launcher accepts standalone 32-bit PowerPC RPX programs.
inline bool IsDiagnosticRpx(std::span<const std::uint8_t> bytes) {
    constexpr std::array<std::uint8_t, 9> signature{0x7f, 'E', 'L', 'F', 1, 2, 1, 0xca, 0xfe};
    constexpr std::size_t elf_header = 52, section_header = 40;
    if (bytes.size() < elf_header || !std::ranges::equal(bytes.first(signature.size()), signature) ||
        BigEndian(bytes.subspan(16, 2)) != 0xfe01 || BigEndian(bytes.subspan(18, 2)) != 20 ||
        BigEndian(bytes.subspan(40, 2)) != elf_header || BigEndian(bytes.subspan(46, 2)) != section_header) return false;
    const auto table = BigEndian(bytes.subspan(32, 4));
    const auto count = BigEndian(bytes.subspan(48, 2));
    return table >= elf_header && table <= bytes.size() && count > 0 && count <= 256 &&
           count <= (bytes.size() - table) / section_header;
}

struct Region {
    std::uint64_t start = 0, size = 0;
    bool Contains(std::uint64_t offset, std::uint64_t length) const {
        return offset <= size && length <= size - offset;
    }
};

class Reader {
public:
    explicit Reader(const std::filesystem::path& path)
        : Reader(::open(path.c_str(), kFileFlags)) {}
    Reader(int directory, const char* leaf) : Reader(::openat(directory, leaf, kFileFlags)) {}
    Reader(const Reader&) = delete;
    Reader& operator=(const Reader&) = delete;
    ~Reader() { if (fd_ >= 0) ::close(fd_); }
    bool Read(std::uint64_t at, std::span<std::uint8_t> bytes) const {
        if (!Region{0, size_}.Contains(at, bytes.size())) return false;
        while (!bytes.empty()) {
            const auto count = ::pread(fd_, bytes.data(), bytes.size(), static_cast<off_t>(at));
            if (count < 0 && errno == EINTR) continue;
            if (count <= 0) return false;
            at += static_cast<std::uint64_t>(count);
            bytes = bytes.subspan(static_cast<std::size_t>(count));
        }
        return true;
    }
    bool Contains(const Region& region) const { return Region{0, size_}.Contains(region.start, region.size); }
    std::uint64_t Size() const { return size_; }

private:
    static constexpr int kFileFlags = O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC;
    explicit Reader(int descriptor) : fd_(descriptor) {
        struct stat status{};
        if (fd_ >= 0 && ::fstat(fd_, &status) == 0 && S_ISREG(status.st_mode) && status.st_size > 0)
            size_ = static_cast<std::uint64_t>(status.st_size);
    }
    int fd_;
    std::uint64_t size_ = 0;
};

inline constexpr std::uint32_t kUnused = 0xffffffffu;
inline constexpr std::size_t kDirectoryEntry = 24, kFileEntry = 32;

struct Entry {
    std::uint32_t at = kUnused, sibling = kUnused, child = kUnused, file = kUnused;
    Region payload;
    std::string name;
};

// WUHB packages have separate directory and file entries. Use the lists from the
// package's own root to find only fixed paths and never extract a path onto the host.
template <bool File>
std::optional<Entry> ReadEntry(const Reader& input, const Region& table, std::uint32_t at,
                              std::optional<std::uint32_t> parent) {
    std::array<std::uint8_t, File ? kFileEntry : kDirectoryEntry> record{};
    if (at == kUnused || at % 4 || !table.Contains(at, record.size()) || !input.Read(table.start + at, record)) return {};
    const auto fields = std::span{record};
    const auto word = [&](std::size_t offset) { return static_cast<std::uint32_t>(BigEndian(fields.subspan(offset, 4))); };
    if (parent && word(0) != *parent) return {};
    const auto length = word(record.size() - 4);
    if (length > 255 || !table.Contains(std::uint64_t{at} + record.size(), length)) return {};
    Entry entry;
    entry.at = at;
    entry.sibling = word(4);
    if constexpr (File) {
        entry.payload = {BigEndian(fields.subspan(8, 8)), BigEndian(fields.subspan(16, 8))};
    } else {
        entry.child = word(8);
        entry.file = word(12);
    }
    std::array<std::uint8_t, 255> name{};
    if (length && !input.Read(table.start + at + record.size(), std::span{name}.first(length))) return {};
    entry.name.assign(reinterpret_cast<const char*>(name.data()), length);
    return entry;
}

template <bool File>
std::optional<Entry> Find(const Reader& input, const Region& table, const Entry& parent, std::string_view name) {
    auto offset = File ? parent.file : parent.child;
    std::optional<Entry> matched;
    for (unsigned count = 0; offset != kUnused && count < 128; ++count) {
        auto entry = ReadEntry<File>(input, table, offset, parent.at);
        if (!entry || entry->sibling == offset) return {};
        offset = entry->sibling;
        if (entry->name != name) continue;
        if (matched) return {};
        matched = std::move(entry);
    }
    return offset == kUnused ? std::move(matched) : std::nullopt;
}

inline std::string DisplayTitle(std::string_view ini) {
    if (ini.starts_with("\xef\xbb\xbf")) ini.remove_prefix(3);
    const auto trim = [](std::string_view value) {
        const auto start = value.find_first_not_of(" \t\r");
        return start == value.npos ? std::string_view{} : value.substr(start, value.find_last_not_of(" \t\r") - start + 1);
    };
    std::string_view short_name, long_name;
    bool menu = false;
    while (!ini.empty()) {
        const auto next = ini.find('\n');
        const auto line = trim(ini.substr(0, next));
        ini.remove_prefix(next == ini.npos ? ini.size() : next + 1);
        if (line.starts_with('[')) { menu = line == "[menu]"; continue; }
        const auto equals = line.find('=');
        if (!menu || equals == line.npos) continue;
        const auto value = trim(line.substr(equals + 1));
        if (value.size() > 240 || std::any_of(value.begin(), value.end(), [](unsigned char c) { return c < 32 || c == 127; }) ||
            !Eden::UsableName(value)) continue;
        const auto key = trim(line.substr(0, equals));
        if (key == "shortname" && short_name.empty()) short_name = value;
        if (key == "longname" && long_name.empty()) long_name = value;
    }
    return Eden::PlainName(short_name.empty() ? long_name : short_name);
}

struct Package {
    Region directories, files, data, executable;
    Entry root;
};

inline std::optional<Package> ReadPackage(const Reader& input) {
    std::array<std::uint8_t, 80> header{};
    if (!input.Read(0, header) || std::memcmp(header.data(), "WUHB", 4) ||
        BigEndian(std::span{header}.subspan(4, 4)) != header.size()) return {};
    const auto number = [&](std::size_t at) { return BigEndian(std::span{header}.subspan(at, 8)); };
    const Region directory_hash{number(8), number(16)}, directories{number(24), number(32)};
    const Region file_hash{number(40), number(48)}, files{number(56), number(64)};
    const auto partition = number(72);
    if (partition < header.size() || partition > directory_hash.start || directory_hash.size < 4 ||
        file_hash.size < 4 || directory_hash.size % 4 || file_hash.size % 4 || directories.size < kDirectoryEntry ||
        files.size < kFileEntry || !input.Contains(directory_hash) || !input.Contains(directories) ||
        !input.Contains(file_hash) || !input.Contains(files) || directory_hash.start + directory_hash.size > directories.start ||
        directories.start + directories.size > file_hash.start || file_hash.start + file_hash.size > files.start) return {};
    const Region data{partition, directory_hash.start - partition};
    const auto root = ReadEntry<false>(input, directories, 0, std::nullopt);
    if (!root || !root->name.empty()) return {};
    const auto code = Find<false>(input, directories, *root, "code");
    if (!code) return {};
    const auto executable = Find<true>(input, files, *code, "root.rpx");
    if (!executable || !data.Contains(executable->payload.start, executable->payload.size)) return {};
    constexpr std::array<std::uint8_t, 9> rpx{0x7f, 'E', 'L', 'F', 1, 2, 1, 0xca, 0xfe};
    std::array<std::uint8_t, rpx.size()> actual{};
    if (executable->payload.size < 32 || !input.Read(data.start + executable->payload.start, actual) || actual != rpx) return {};
    return Package{directories, files, data, {data.start + executable->payload.start, executable->payload.size}, *root};
}

inline std::vector<std::uint8_t> ReadDiagnosticRpx(const Reader& input, const Region& region, std::size_t limit) {
    if (region.size < 52 || region.size > limit || !input.Contains(region)) return {};
    std::vector<std::uint8_t> image(static_cast<std::size_t>(region.size));
    if (!input.Read(region.start, image) || !IsDiagnosticRpx(image)) return {};
    return image;
}

// A name is optional. An absent return means the container's header, tables or
// required executable could not be verified for catalog browsing.
inline std::optional<std::string> ReadTitle(const std::filesystem::path& path, bool validate_rpx = false) {
    const Reader input(path);
    const auto package = ReadPackage(input);
    if (!package || (validate_rpx && ReadDiagnosticRpx(input, package->executable, 8u << 20).empty())) return {};
    const auto meta = Find<false>(input, package->directories, package->root, "meta");
    if (!meta) return std::string{};
    const auto ini = Find<true>(input, package->files, *meta, "meta.ini");
    if (!ini || ini->payload.size > 4096 || !package->data.Contains(ini->payload.start, ini->payload.size)) return std::string{};
    std::string metadata(static_cast<std::size_t>(ini->payload.size), '\0');
    auto buffer = std::span{reinterpret_cast<std::uint8_t*>(metadata.data()), metadata.size()};
    if (!input.Read(package->data.start + ini->payload.start, buffer)) return std::string{};
    return DisplayTitle(metadata);
}

} // namespace HomebrewWiiU
} // namespace Nightshade::Systems
