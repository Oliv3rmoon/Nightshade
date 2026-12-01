// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "../game_name.h"
#include "../../third_party/miniz/miniz.h"
#include "directory_fd.h"
#include "catalog.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <optional>
#include <span>
#include <vector>

namespace Nightshade::Systems::HomebrewVita {

inline constexpr std::size_t kMaxSfoBytes = 64u << 10;
inline constexpr int kReadFlags = O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC;

inline std::uint32_t Little(std::span<const std::uint8_t> bytes) {
    std::uint32_t value = 0;
    for (std::size_t i = 0; i < bytes.size(); ++i) value |= std::uint32_t{bytes[i]} << (i * 8);
    return value;
}

inline bool TitleIdCharacter(char c) {
    return (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
}

// A VitaSDK application PARAM.SFO uses the PSF 1.01 header, a bounded key
// table and typed little-endian entries. An empty title asks for a filename fallback.
inline std::optional<std::string> SfoTitle(std::span<const std::uint8_t> bytes) {
    if (bytes.size() < 20 || bytes.size() > kMaxSfoBytes ||
        Little(bytes.first(4)) != 0x46535000u || Little(bytes.subspan(4, 4)) != 0x00000101u) return {};
    const auto key_offset = Little(bytes.subspan(8, 4));
    const auto value_offset = Little(bytes.subspan(12, 4));
    const auto count = Little(bytes.subspan(16, 4));
    if (!count || count > 256 || key_offset < 20 + 16 * count ||
        value_offset < key_offset || value_offset > bytes.size()) return {};
    const auto keys = std::string_view(reinterpret_cast<const char*>(bytes.data() + key_offset), value_offset - key_offset);
    const auto values = bytes.subspan(value_offset);
    std::optional<std::string_view> category, id, content_id, system_version, title, short_title;
    for (unsigned i = 0; i < count; ++i) {
        const auto entry = bytes.subspan(20 + 16 * i, 16);
        const auto key = Little(entry.first(2));
        const auto size = Little(entry.subspan(4, 4));
        const auto capacity = Little(entry.subspan(8, 4));
        const auto offset = Little(entry.subspan(12, 4));
        if (key >= keys.size() || offset > values.size() || capacity > values.size() - offset || size > capacity)
            return {};
        const auto end = keys.find('\0', key);
        if (end == keys.npos || end == key || end - key > 63) return {};
        const auto name = keys.substr(key, end - key);
        auto* field = name == "CATEGORY" ? &category : name == "TITLE_ID" ? &id :
                      name == "CONTENT_ID" ? &content_id : name == "PSP2_DISP_VER" ? &system_version :
                      name == "TITLE" ? &title : name == "STITLE" ? &short_title : nullptr;
        if (!field) continue;
        if (field->has_value() || entry[3] != 2 || !size || size > 512) return {};
        const std::string_view text(reinterpret_cast<const char*>(values.data() + offset), size);
        if (text.find('\0') != size - 1) return {};
        *field = text.substr(0, size - 1);
    }
    if (category != "gd" || !id || id->size() != 9 || !std::all_of(id->begin(), id->end(), TitleIdCharacter))
        return {};
    if (content_id && !content_id->empty()) {
        // VitaSDK's default content ID identifies the title as a homebrew package.
        if (content_id->size() != 36 || !content_id->starts_with("HB") || (*content_id)[6] != '-' ||
            content_id->substr(7, 9) != *id || content_id->substr(16, 4) != "_00-" ||
            !std::all_of(content_id->begin() + 2, content_id->begin() + 6, TitleIdCharacter) ||
            !std::all_of(content_id->begin() + 20, content_id->end(), TitleIdCharacter)) return {};
    } else if (system_version != "00.000") {
        return {};
    }
    for (auto text : {title, short_title}) {
        if (!text || !Eden::UsableName(*text) ||
            std::any_of(text->begin(), text->end(), [](unsigned char c) { return c < 32 || c == 127; })) continue;
        return Eden::PlainName(*text);
    }
    return std::string{};
}

struct File {
    int fd;
    explicit File(int descriptor) : fd(descriptor) {}
    File(const File&) = delete;
    File& operator=(const File&) = delete;
    ~File() { if (fd >= 0) ::close(fd); }

    std::uint64_t RegularSize() const {
        struct stat status{};
        return fd >= 0 && ::fstat(fd, &status) == 0 && S_ISREG(status.st_mode) && status.st_size > 0 ?
            static_cast<std::uint64_t>(status.st_size) : 0;
    }
    bool Read(std::uint64_t at, std::span<std::uint8_t> bytes) const {
        while (!bytes.empty()) {
            const auto count = ::pread(fd, bytes.data(), bytes.size(), static_cast<off_t>(at));
            if (count < 0 && errno == EINTR) continue;
            if (count <= 0) return false;
            at += static_cast<std::uint64_t>(count);
            bytes = bytes.subspan(static_cast<std::size_t>(count));
        }
        return true;
    }
};

inline std::optional<std::string> ReadFolderTitle(const std::filesystem::path& path) {
    int error = 0;
    const File folder(OpenDirectoryNoLinks(path.native(), error));
    if (folder.fd < 0) return {};
    const File sys(::openat(folder.fd, "sce_sys", kDirectoryFlags));
    if (sys.fd < 0) return {};
    struct stat status{};
    if (::fstatat(sys.fd, "package", &status, AT_SYMLINK_NOFOLLOW) == 0 || errno != ENOENT ||
        ::fstatat(folder.fd, "eboot.bin", &status, AT_SYMLINK_NOFOLLOW) != 0 ||
        !S_ISREG(status.st_mode) || status.st_size <= 0) return {};
    const File sfo(::openat(sys.fd, "param.sfo", kReadFlags));
    const auto size = sfo.RegularSize();
    if (!size || size > kMaxSfoBytes) return {};
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(size));
    return sfo.Read(0, bytes) ? SfoTitle(bytes) : std::nullopt;
}

class Zip {
public:
    Zip(const File& file, std::uint64_t size) : file_(file), size_(size) {
        zip.m_pRealloc = [](void*, void* previous, std::size_t items, std::size_t size) -> void* {
            constexpr std::size_t metadata_allocation = 512u << 10;
            if (size && items > metadata_allocation / size) return nullptr;
            return std::realloc(previous, items * size);
        };
        zip.m_pIO_opaque = this;
        zip.m_pRead = [](void* context, mz_uint64 at, void* output, std::size_t count) -> std::size_t {
            auto& reader = *static_cast<Zip*>(context);
            if (at > reader.size_ || count > reader.size_ - at || count > reader.budget_) return 0;
            reader.budget_ -= count;
            return reader.file_.Read(at, {static_cast<std::uint8_t*>(output), count}) ? count : 0;
        };
    }
    Zip(const Zip&) = delete;
    Zip& operator=(const Zip&) = delete;
    ~Zip() { if (zip.m_pState) mz_zip_reader_end(&zip); }

    bool ValidEntry(const mz_zip_archive_file_stat& entry, std::string_view name) const {
        constexpr unsigned unix_type = 0170000, regular = 0100000;
        const auto kind = (entry.m_external_attr >> 16) & unix_type;
        const auto central = zip.m_central_directory_file_ofs;
        const auto offset = entry.m_local_header_ofs;
        std::array<std::uint8_t, 30> header{};
        if (!entry.m_is_supported || entry.m_is_directory || !entry.m_comp_size || !entry.m_uncomp_size ||
            (entry.m_external_attr & 0x18u) || (kind && kind != regular) ||
            offset > central || header.size() > central - offset || !file_.Read(offset, header)) return false;
        const std::span fields{header};
        const auto data_offset = offset + header.size() + name.size() + Little(fields.subspan(28, 2));
        return Little(fields.first(4)) == 0x04034b50u && Little(fields.subspan(6, 2)) == entry.m_bit_flag &&
            Little(fields.subspan(8, 2)) == entry.m_method && Little(fields.subspan(26, 2)) == name.size() &&
            data_offset <= central && entry.m_comp_size <= central - data_offset;
    }
    mz_zip_archive zip{};

private:
    const File& file_;
    const std::uint64_t size_;
    std::size_t budget_ = 1u << 20;
};

inline std::optional<std::string> ReadArchiveTitle(const std::filesystem::path& path, bool diagnostic = false) {
    int error = 0;
    const File folder(OpenDirectoryNoLinks(path.parent_path().native(), error));
    if (folder.fd < 0) return {};
    const File file(::openat(folder.fd, path.filename().c_str(), kReadFlags));
    const auto size = file.RegularSize();
    std::array<std::uint8_t, 4> signature{};
    if (size < 22 || !file.Read(0, signature) || Little(signature) != 0x04034b50u) return {};
    Zip reader(file, size);
    auto& zip = reader.zip;
    if (!mz_zip_reader_init(&zip, size, MZ_ZIP_FLAG_DO_NOT_SORT_CENTRAL_DIRECTORY)) return {};
    const auto count = mz_zip_reader_get_num_files(&zip);
    if (count < 2 || count > 4096 || (diagnostic && count != 2)) return {};
    std::optional<mz_zip_archive_file_stat> sfo;
    bool eboot = false;
    for (mz_uint i = 0; i < count; ++i) {
        std::array<char, MZ_ZIP_MAX_ARCHIVE_FILENAME_SIZE> name{};
        const auto length = mz_zip_reader_get_filename(&zip, i, nullptr, 0);
        if (length < 2 || length > name.size()) return {};
        mz_zip_reader_get_filename(&zip, i, name.data(), length);
        const std::string_view member(name.data(), length - 1);
        const auto relative_member = member.ends_with('/') ? member.substr(0, member.size() - 1) : member;
        if (!ValidRelativePath(relative_member) || member == "sce_sys/package" || member.starts_with("sce_sys/package/"))
            return {};
        if (member != "eboot.bin" && member != "sce_sys/param.sfo") continue;
        mz_zip_archive_file_stat entry{};
        if (!mz_zip_reader_file_stat(&zip, i, &entry) || !reader.ValidEntry(entry, member) ||
            !mz_zip_validate_file(&zip, i, MZ_ZIP_FLAG_VALIDATE_HEADERS_ONLY)) return {};
        if (member == "eboot.bin") {
            if (eboot || (diagnostic && (entry.m_uncomp_size > (8u << 20) ||
                                          !mz_zip_validate_file(&zip, i, 0)))) return {};
            eboot = true;
        } else {
            if (sfo || entry.m_uncomp_size > kMaxSfoBytes || entry.m_comp_size > kMaxSfoBytes) return {};
            sfo = entry;
        }
    }
    if (!sfo || !eboot) return {};
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(sfo->m_uncomp_size));
    return mz_zip_reader_extract_to_mem(&zip, sfo->m_file_index, bytes.data(), bytes.size(), 0) ?
        SfoTitle(bytes) : std::nullopt;
}

} // namespace Nightshade::Systems::HomebrewVita
