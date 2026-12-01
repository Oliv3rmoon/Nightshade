// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace Nightshade::Systems {
inline constexpr std::size_t kMaxRomArchiveBytes = 128u << 20;

struct ArchivedRom {
    std::string filename;    // Basename supplied to the raw ROM format policy.
    std::string member_path; // Validated relative path inside the ZIP.
    std::vector<std::uint8_t> bytes;
};

// Both decoders use the core's policy for a raw ROM basename. An archive must contain
// exactly one matching regular file. The input and filesystem are never changed.
// On failure the returned optional is empty and error describes the problem.
std::optional<ArchivedRom> ExtractZipRom(std::span<const std::uint8_t> archive,
                                    const std::function<bool(std::string_view)>& accepts,
                                    std::string& error);
std::optional<ArchivedRom> Extract7zRom(std::span<const std::uint8_t> archive,
                                         const std::function<bool(std::string_view)>& accepts,
                                         std::string& error);

namespace ArchiveDetail {
inline constexpr std::size_t kMaxEntries = 256;
inline constexpr std::size_t kMaxBasenameBytes = 255;
inline constexpr std::string_view kSeparators = "/\\";
enum class MemberPath { regular, metadata, invalid };

inline MemberPath InspectMemberPath(std::string_view path) {
    if (std::any_of(path.begin(), path.end(), [](unsigned char c) {
            return c < 32 || c == 127 || c == ':';
        })) return MemberPath::invalid;
    bool metadata = false;
    for (;;) {
        const auto separator = path.find_first_of(kSeparators);
        const auto part = path.substr(0, separator);
        if (part.empty() || part == "." || part == "..") return MemberPath::invalid;
        metadata |= part.front() == '.' || part == "__MACOSX";
        if (separator == path.npos) return metadata ? MemberPath::metadata : MemberPath::regular;
        path.remove_prefix(separator + 1);
    }
}
} // namespace ArchiveDetail
} // namespace Nightshade::Systems
