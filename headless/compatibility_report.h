// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "systems/catalog.h"
#include "systems/directory_fd.h"
#include "update_check/self_update_sha256.h"
#include <algorithm>
#include <array>
#include <cerrno>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace Nightshade::Compatibility {

using Digest = std::array<std::uint8_t, 32>;
enum class ContentKind { game_bytes, disc_image, disc_tracks, switch_build };
struct Content {
    ContentKind kind;
    Digest digest;
};
struct Draft {
    Systems::System system;
    Content content;
};
enum class Outcome { played, issues, could_not_play };

inline constexpr std::size_t kMaxReportBytes = 512;
inline constexpr const char* kExportName = "compatibility-report.json";

inline const char* IdentifierType(ContentKind kind) {
    switch (kind) {
    case ContentKind::game_bytes: return "game-sha256";
    case ContentKind::disc_image: return "disc-image-fingerprint";
    case ContentKind::disc_tracks: return "disc-tracks-sha256";
    case ContentKind::switch_build: return "switch-build-sha256";
    }
    return nullptr;
}
inline const char* OutcomeCode(Outcome outcome) {
    switch (outcome) {
    case Outcome::played: return "played";
    case Outcome::issues: return "issues";
    case Outcome::could_not_play: return "could_not_play";
    }
    return nullptr;
}
inline bool Valid(const Draft& report) {
    const auto& descriptor = Systems::Describe(report.system);
    if (descriptor.system != report.system || report.content.digest == Digest{} || !IdentifierType(report.content.kind)) return false;
    if (report.content.kind == ContentKind::switch_build) return report.system == Systems::System::switch1;
    return descriptor.engine == Systems::Engine::libretro;
}
inline std::optional<Draft> SwitchDraft(std::span<const std::uint8_t> build_id) {
    if (build_id.size() != Digest{}.size() || std::all_of(build_id.begin(), build_id.end(), [](auto byte) { return byte == 0; })) return {};
    Draft draft{Systems::System::switch1, {ContentKind::switch_build, {}}};
    self_update_sha256 hash;
    self_update_sha256_start(&hash);
    self_update_sha256_add(&hash, build_id.data(), build_id.size());
    self_update_sha256_finish(&hash, draft.content.digest.data());
    return draft;
}

// The same fixed schema and byte representation is used in the preview and on disk.
// Only the compiled release, registered catalog identifiers, content and choice enter here.
inline std::string Encode(const Draft& report, std::string_view release, std::optional<Outcome> outcome) {
    if (!Valid(report) || (outcome && !OutcomeCode(*outcome))) return {};
    // The package's contentVersion is exactly NN.NNN.NNN.
    if (release.size() != 10) return {};
    for (std::size_t i = 0; i < release.size(); ++i) {
        const bool separator = i == 2 || i == 6;
        const char character = release[i];
        if (separator ? character != '.' : (character < '0' || character > '9')) return {};
    }
    const auto& descriptor = Systems::Describe(report.system);
    char hash[65];
    self_update_sha256_hex(report.content.digest.data(), hash);
    std::string result = "{\n  \"schema\": \"nightshade-compatibility/1\",\n  \"release\": \"";
    result += release;
    result += "\",\n  \"system\": \"";
    result += descriptor.id;
    result += "\",\n  \"core\": \"";
    result += descriptor.core;
    result += "\",\n  \"content_type\": \"";
    result += IdentifierType(report.content.kind);
    result += "\",\n  \"content_id\": \"";
    result += hash;
    result += "\",\n  \"outcome\": ";
    if (outcome) {
        result += '"';
        result += OutcomeCode(*outcome);
        result += '"';
    } else result += "null";
    result += "\n}\n";
    return result.size() <= kMaxReportBytes ? result : std::string{};
}

inline bool Export(const std::string& directory, const Draft& report, std::string_view release, Outcome outcome) {
    const auto bytes = Encode(report, release, outcome);
    if (bytes.empty()) return false;
    int error = 0;
    const int folder = Systems::OpenDirectoryNoLinks(directory, error, Systems::DirectoryRootAliases::darwin_temporary);
    if (folder < 0) return false;
    struct Close { int fd; ~Close() { ::close(fd); } } close{folder};
    constexpr const char* staging = "compatibility-report.json.pending";
    const int file = ::openat(folder, staging, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (file < 0) return false;
    bool ok = true;
    for (std::size_t at = 0; at < bytes.size();) {
        const auto count = ::write(file, bytes.data() + at, bytes.size() - at);
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) { ok = false; break; }
        at += static_cast<std::size_t>(count);
    }
    if (ok && ::fsync(file) != 0) ok = false;
    if (::close(file) != 0) ok = false;
    if (ok && ::renameat(folder, staging, folder, kExportName) == 0) return true;
    ::unlinkat(folder, staging, 0);
    return false;
}

} // namespace Nightshade::Compatibility
