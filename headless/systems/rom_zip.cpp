// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#include "rom_archive.h"

#include "miniz/miniz.h"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <cstring>
#include <utility>

namespace Nightshade::Systems {
namespace {
using namespace ArchiveDetail;
constexpr std::size_t kMaxMetadataAllocation = 512u << 10;

// miniz allocates and indexes the central directory before exposing its count.
// Bound that allocation independently of the input and extracted content sizes.
void* ReallocateMetadata(void*, void* previous, std::size_t items, std::size_t size) {
    if (size != 0 && items > kMaxMetadataAllocation / size) return nullptr;
    return std::realloc(previous, items * size);
}

struct ZipReader {
    explicit ZipReader(std::span<const std::uint8_t> input) : bytes(input) {
        zip.m_pRealloc = ReallocateMetadata;
        zip.m_pIO_opaque = &bytes;
        zip.m_pRead = [](void* input, mz_uint64 offset, void* output, std::size_t count) -> std::size_t {
            const auto view = *static_cast<const std::span<const std::uint8_t>*>(input);
            if (offset >= view.size()) return 0;
            const auto at = static_cast<std::size_t>(offset);
            const auto read = std::min(count, view.size() - at);
            if (read) std::memcpy(output, view.data() + at, read);
            return read;
        };
    }

    ZipReader(const ZipReader&) = delete;
    ZipReader& operator=(const ZipReader&) = delete;
    ~ZipReader() {
        if (zip.m_pState) mz_zip_reader_end(&zip);
    }

    std::span<const std::uint8_t> bytes;
    mz_zip_archive zip{};
};

bool RegularFile(const mz_zip_archive_file_stat& entry) {
    // The high 16 bits hold Unix mode when available. A missing mode is normal
    // for Windows archives. Symlinks and other special files are not ROMs.
    constexpr unsigned kFileType = 0170000;
    constexpr unsigned kRegular = 0100000;
    const auto kind = (entry.m_external_attr >> 16) & kFileType;
    return kind == 0 || kind == kRegular;
}

bool LocalHeaderMatches(std::span<const std::uint8_t> bytes, const mz_zip_archive_file_stat& entry) {
    if (entry.m_local_header_ofs > bytes.size()) return false;
    const auto header = bytes.subspan(static_cast<std::size_t>(entry.m_local_header_ofs));
    if (header.size() < 10 || entry.m_comp_size > header.size()) return false;
    const auto little16 = [&](std::size_t at) { return header[at] | (header[at + 1] << 8); };
    // The central directory and local header must agree on flags and compression.
    return little16(6) == entry.m_bit_flag && little16(8) == entry.m_method;
}
} // namespace

std::optional<ArchivedRom> ExtractZipRom(std::span<const std::uint8_t> archive,
                                    const std::function<bool(std::string_view)>& accepts,
                                    std::string& error) {
    error.clear();
    const auto fail = [&](const char* reason) -> std::optional<ArchivedRom> {
        error = reason;
        return std::nullopt;
    };
    if (archive.empty() || archive.size() > kMaxRomArchiveBytes)
        return fail("The ZIP is empty or larger than 128 MiB.");
    if (!accepts) return fail("This emulator has no supported ZIP game formats.");

    ZipReader reader(archive);
    auto& zip = reader.zip;
    if (!mz_zip_reader_init(&zip, archive.size(), MZ_ZIP_FLAG_DO_NOT_SORT_CENTRAL_DIRECTORY))
        return fail("The ZIP is invalid or its directory is too large.");
    const auto count = mz_zip_reader_get_num_files(&zip);
    if (count > kMaxEntries) return fail("The ZIP contains more than 256 entries.");

    std::optional<mz_zip_archive_file_stat> selected;
    ArchivedRom result;
    std::array<char, MZ_ZIP_MAX_ARCHIVE_FILENAME_SIZE> filename;
    for (mz_uint index = 0; index < count; ++index) {
        mz_zip_archive_file_stat entry{};
        if (!mz_zip_reader_file_stat(&zip, index, &entry))
            return fail("The ZIP contains an invalid entry.");
        if (entry.m_is_directory || (entry.m_external_attr & 8u)) continue; // DOS volume label
        const auto length = mz_zip_reader_get_filename(&zip, index, nullptr, 0);
        if (length < 2 || length > filename.size())
            return fail("The ZIP contains an invalid member name.");
        mz_zip_reader_get_filename(&zip, index, filename.data(), length);
        const std::string_view path(filename.data(), length - 1);
        const auto slash = path.find_last_of(kSeparators);
        const auto basename = slash == path.npos ? path : path.substr(slash + 1);
        if (basename.empty() || !accepts(basename)) continue;
        const auto kind = InspectMemberPath(path);
        if (kind == MemberPath::metadata) continue;
        if (kind == MemberPath::invalid || basename.size() > kMaxBasenameBytes || !RegularFile(entry))
            return fail("The ZIP contains an unsafe game entry.");
        if (!entry.m_is_supported)
            return fail("The ZIP's game is encrypted or uses unsupported compression.");
        if (selected) return fail("The ZIP contains multiple supported games. Keep one game per ZIP.");
        selected = entry;
        result.filename = basename;
        result.member_path = path;
    }
    if (!selected) return fail("The ZIP contains no game supported by this emulator.");
    const auto& entry = *selected;
    if (!entry.m_uncomp_size || entry.m_uncomp_size > kMaxRomArchiveBytes)
        return fail("The ZIP's game is empty or larger than 128 MiB.");
    if (!entry.m_comp_size || !LocalHeaderMatches(archive, entry) ||
        !mz_zip_validate_file(&zip, entry.m_file_index, MZ_ZIP_FLAG_VALIDATE_HEADERS_ONLY))
        return fail("The ZIP's game has inconsistent or damaged headers.");

    result.bytes.resize(static_cast<std::size_t>(entry.m_uncomp_size));
    if (!mz_zip_reader_extract_to_mem(&zip, entry.m_file_index, result.bytes.data(), result.bytes.size(), 0))
        return fail("The ZIP's game could not be extracted or failed its checksum.");
#ifdef MINIZ_DISABLE_ZIP_READER_CRC32_CHECKS
    if (mz_crc32(MZ_CRC32_INIT, result.bytes.data(), result.bytes.size()) != entry.m_crc32)
        return fail("The ZIP's game failed its checksum.");
#endif
    return result;
}
} // namespace Nightshade::Systems
