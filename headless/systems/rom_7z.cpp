// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#include "rom_archive.h"

#include "lzma_sdk/7z.h"
#include "lzma_sdk/7zCrc.h"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <cstring>
#include <new>
#include <utility>

namespace Nightshade::Systems {
namespace {
using namespace ArchiveDetail;
constexpr std::size_t kMaxMetadataBytes = 2u << 20;
// SDK metadata, full solid-block output, scratch space and the returned
// member all count toward this budget. The caller owns the input separately.
constexpr std::size_t kMaxDecodeBytes = 160u << 20;
constexpr std::size_t kMaxSolidBytes = 128u << 20;
constexpr std::size_t kMaxPathUnits = 1024;

struct MemoryReader : ILookInStream {
    explicit MemoryReader(std::span<const std::uint8_t> input)
        : ILookInStream{Peek, Advance, Copy, Position}, bytes(input) {}

    static SRes Peek(ILookInStreamPtr stream, const void** destination, std::size_t* size) {
        const auto& reader = *static_cast<const MemoryReader*>(stream);
        *size = std::min(*size, reader.bytes.size() - reader.at);
        *destination = reader.bytes.data() + reader.at;
        return SZ_OK;
    }

    static SRes Advance(ILookInStreamPtr stream, std::size_t count) {
        const auto& reader = *static_cast<const MemoryReader*>(stream);
        if (count > reader.bytes.size() - reader.at) return SZ_ERROR_INPUT_EOF;
        reader.at += count;
        return SZ_OK;
    }

    static SRes Copy(ILookInStreamPtr stream, void* destination, std::size_t* size) {
        const void* start;
        Peek(stream, &start, size);
        if (*size) std::memcpy(destination, start, *size);
        return Advance(stream, *size);
    }

    static SRes Position(ILookInStreamPtr stream, Int64* delta, ESzSeek origin) {
        const auto& reader = *static_cast<const MemoryReader*>(stream);
        const auto end = static_cast<Int64>(reader.bytes.size());
        Int64 base = 0;
        switch (origin) {
        case SZ_SEEK_SET: break;
        case SZ_SEEK_CUR: base = static_cast<Int64>(reader.at); break;
        case SZ_SEEK_END: base = end; break;
        default: return SZ_ERROR_PARAM;
        }
        if (*delta < -base || *delta > end - base) return SZ_ERROR_INPUT_EOF;
        *delta += base;
        reader.at = static_cast<std::size_t>(*delta);
        return SZ_OK;
    }

    std::span<const std::uint8_t> bytes;
    mutable std::size_t at = 0;
};

struct DecoderMemory : ISzAlloc {
    DecoderMemory() : ISzAlloc{Reserve, Release} {}

    struct alignas(std::max_align_t) Block { std::size_t size; };

    static void* Reserve(ISzAllocPtr allocator, std::size_t size) {
        const auto& pool = *static_cast<const DecoderMemory*>(allocator);
        const auto remaining = pool.limit - pool.used;
        if (!size || remaining < sizeof(Block) || size > remaining - sizeof(Block)) return nullptr;
        const auto total = size + sizeof(Block);
        auto* storage = std::malloc(total);
        if (!storage) return nullptr;
        auto* block = new (storage) Block{total};
        pool.used += total;
        return block + 1;
    }

    static void Release(ISzAllocPtr allocator, void* address) {
        if (!address) return;
        const auto& pool = *static_cast<const DecoderMemory*>(allocator);
        auto* block = static_cast<Block*>(address) - 1;
        pool.used -= block->size;
        std::free(block);
    }

    std::size_t limit = kMaxMetadataBytes;
    mutable std::size_t used = 0;
};

struct Decoder {
    Decoder() { SzArEx_Init(&index); }
    Decoder(const Decoder&) = delete;
    Decoder& operator=(const Decoder&) = delete;
    ~Decoder() {
        memory.Free(&memory, solid);
        SzArEx_Free(&index, &memory);
    }

    DecoderMemory memory;
    CSzArEx index{};
    Byte* solid = nullptr;
};

void AppendUtf8(std::string& text, unsigned codepoint) {
    const auto add = [&](unsigned byte) { text += static_cast<char>(byte); };
    if (codepoint < 0x80) {
        add(codepoint);
    } else if (codepoint < 0x800) {
        add(0xc0 | codepoint >> 6);
        add(0x80 | (codepoint & 0x3f));
    } else if (codepoint < 0x10000) {
        add(0xe0 | codepoint >> 12);
        add(0x80 | (codepoint >> 6 & 0x3f));
        add(0x80 | (codepoint & 0x3f));
    } else {
        add(0xf0 | codepoint >> 18);
        add(0x80 | (codepoint >> 12 & 0x3f));
        add(0x80 | (codepoint >> 6 & 0x3f));
        add(0x80 | (codepoint & 0x3f));
    }
}

std::string ReadMemberPath(const CSzArEx& archive, UInt32 index) {
    std::array<UInt16, kMaxPathUnits + 1> name;
    const auto length = SzArEx_GetFileNameUtf16(&archive, index, nullptr);
    if (length < 2 || length > name.size() || SzArEx_GetFileNameUtf16(&archive, index, name.data()) != length ||
        name[length - 1] != 0) return {};
    std::string text;
    text.reserve(length - 1);
    for (std::size_t i = 0; i + 1 < length; ++i) {
        unsigned codepoint = name[i];
        if (codepoint >= 0xd800 && codepoint < 0xdc00) {
            if (i + 2 >= length || name[i + 1] < 0xdc00 || name[i + 1] >= 0xe000) return {};
            codepoint = 0x10000 + ((codepoint - 0xd800) << 10) + (name[++i] - 0xdc00);
        } else if (codepoint == 0 || (codepoint >= 0xdc00 && codepoint < 0xe000)) {
            return {};
        }
        AppendUtf8(text, codepoint);
    }
    return text;
}

bool RegularFile(const CSzArEx& archive, UInt32 index) {
    if (!SzBitWithVals_Check(&archive.Attribs, index)) return true;
    const auto attributes = archive.Attribs.Vals[index];
    const auto unix_type = (attributes >> 16) & 0170000u;
    constexpr UInt32 kVolumeLabel = 8, kReparsePoint = 0x400;
    return !(attributes & (kVolumeLabel | kReparsePoint)) && (unix_type == 0 || unix_type == 0100000u);
}
} // namespace

std::optional<ArchivedRom> Extract7zRom(std::span<const std::uint8_t> archive,
                                  const std::function<bool(std::string_view)>& accepts,
                                  std::string& error) {
    error.clear();
    const auto fail = [&](const char* reason) -> std::optional<ArchivedRom> {
        error = reason;
        return std::nullopt;
    };
    if (archive.empty() || archive.size() > kMaxRomArchiveBytes)
        return fail("The 7z archive is empty or larger than 128 MiB.");
    if (!accepts) return fail("This emulator has no supported 7z game formats.");

    // The SDK shares this immutable table after its one-time initialization.
    static const bool crc_ready = (CrcGenerateTable(), true);
    (void)crc_ready;
    MemoryReader reader(archive);
    Decoder decoder;
    const auto status = SzArEx_Open(&decoder.index, &reader, &decoder.memory, &decoder.memory);
    if (status == SZ_ERROR_UNSUPPORTED)
        return fail("The 7z archive is encrypted or uses unsupported compression.");
    if (status != SZ_OK) return fail("The 7z archive is invalid or its directory is too large.");

    const auto& index = decoder.index;
    if (index.NumFiles > kMaxEntries) return fail("The 7z archive contains more than 256 entries.");
    std::optional<UInt32> selected;
    ArchivedRom result;
    for (UInt32 entry = 0; entry < index.NumFiles; ++entry) {
        if (SzArEx_IsDir(&index, entry)) continue;
        auto path = ReadMemberPath(index, entry);
        if (path.empty()) return fail("The 7z archive contains an invalid member name.");
        const std::string_view member(path);
        const auto slash = member.find_last_of(kSeparators);
        const auto basename = slash == member.npos ? member : member.substr(slash + 1);
        if (basename.empty() || !accepts(basename)) continue;
        const auto kind = InspectMemberPath(member);
        if (kind == MemberPath::metadata) continue;
        if (kind == MemberPath::invalid || basename.size() > kMaxBasenameBytes || !RegularFile(index, entry))
            return fail("The 7z archive contains an unsafe game entry.");
        if (selected) return fail("The 7z archive contains multiple supported games. Keep one game per archive.");
        selected = entry;
        result.filename = basename;
        std::replace(path.begin(), path.end(), '\\', '/');
        result.member_path = std::move(path);
    }
    if (!selected) return fail("The 7z archive contains no game supported by this emulator.");

    const auto member_size = SzArEx_GetFileSize(&index, *selected);
    if (!member_size || member_size > kMaxRomArchiveBytes)
        return fail("The 7z archive's game is empty or larger than 128 MiB.");
    const auto folder = index.FileToFolder[*selected];
    if (folder >= index.db.NumFolders) return fail("The 7z archive's game has invalid folder metadata.");
    if (SzAr_GetFolderUnpackSize(&index.db, folder) > kMaxSolidBytes)
        return fail("The game's solid 7z block is larger than 128 MiB.");
    if (!SzBitWithVals_Check(&index.CRCs, *selected) && !SzBitWithVals_Check(&index.db.FolderCRCs, folder))
        return fail("The 7z archive has no checksum for the selected game.");

    decoder.memory.limit = kMaxDecodeBytes;
    UInt32 block = static_cast<UInt32>(-1);
    std::size_t block_size = 0, offset = 0, size = 0;
    const auto decoded = SzArEx_Extract(&index, &reader, *selected, &block, &decoder.solid, &block_size,
                                       &offset, &size, &decoder.memory, &decoder.memory);
    if (decoded == SZ_ERROR_UNSUPPORTED)
        return fail("The 7z archive's game is encrypted or uses unsupported compression.");
    if (decoded == SZ_ERROR_MEM || size > decoder.memory.limit - decoder.memory.used)
        return fail("The 7z archive exceeds the decoder's memory budget.");
    if (decoded != SZ_OK || !decoder.solid || size != member_size || offset > block_size || size > block_size - offset)
        return fail("The 7z archive's game could not be extracted or failed its checksum.");
    try {
        result.bytes.assign(decoder.solid + offset, decoder.solid + offset + size);
    } catch (const std::bad_alloc&) {
        return fail("The 7z archive exceeds the decoder's memory budget.");
    }
    return result;
}
} // namespace Nightshade::Systems
