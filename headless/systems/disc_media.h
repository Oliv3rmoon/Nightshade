// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "catalog.h"
#include "../compatibility_report.h"
#include "../update_check/self_update_sha256.h"

#include <algorithm>
#include <array>
#include <cerrno>
#include <fcntl.h>
#include <filesystem>
#include <set>
#include <sys/stat.h>
#include <unistd.h>

namespace Nightshade::Systems {
namespace DiscMedia {
namespace fs = std::filesystem;
constexpr std::size_t kCueMaxBytes = 1024 * 1024;
constexpr std::size_t kCueMaxLine = 1022; // SwanStation's physical line buffer has room for 1023 bytes and a terminator.

inline std::string Lower(std::string_view text) {
    std::string result(text);
    for (char& c : result) if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    return result;
}

inline std::optional<std::string_view> CueToken(std::string_view& text) {
    const auto first = text.find_first_not_of(" \t\r");
    if (first == text.npos) {
        text = {};
        return std::string_view{};
    }
    text.remove_prefix(first);
    if (text.front() == '"') {
        const auto last = text.find('"', 1);
        if (last == text.npos) return {};
        const auto token = text.substr(1, last - 1);
        text.remove_prefix(last + 1);
        return token;
    }
    const auto end = text.find_first_of(" \t\r");
    const auto token = text.substr(0, end);
    text.remove_prefix(token.size());
    return token;
}

inline bool AddDiscFile(const fs::path& path, self_update_sha256& hash, std::string_view magic = {},
                        std::string* cue = nullptr, self_update_sha256* report = nullptr) {
    const int file = ::open(path.c_str(), O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
    if (file < 0) return false;
    struct Close { int file; ~Close() { (void)::close(file); } } close{file};
    struct stat info {};
    if (::fstat(file, &info) != 0 || !S_ISREG(info.st_mode) || info.st_size <= 0 ||
        static_cast<std::uintmax_t>(info.st_size) < magic.size() ||
        (cue && static_cast<std::uintmax_t>(info.st_size) > kCueMaxBytes)) return false;
    auto left = static_cast<std::uint64_t>(info.st_size);
    std::array<std::uint8_t, 8> length {};
    for (unsigned i = 0; i < length.size(); ++i) length[i] = static_cast<std::uint8_t>(left >> (8 * i));
    self_update_sha256_add(&hash, length.data(), length.size());
    if (report) self_update_sha256_add(report, length.data(), length.size());
    if (cue) cue->reserve(static_cast<std::size_t>(left));
    std::array<char, 65536> buffer;
    while (left) {
        const auto count = ::read(file, buffer.data(), std::min<std::uint64_t>(buffer.size(), left));
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) return false;
        const auto bytes = static_cast<std::size_t>(count);
        const std::string_view chunk(buffer.data(), bytes);
        const auto expected = std::min(magic.size(), bytes);
        if (chunk.substr(0, expected) != magic.substr(0, expected)) return false;
        magic.remove_prefix(expected);
        if (cue) cue->append(chunk);
        self_update_sha256_add(&hash, chunk.data(), chunk.size());
        if (report) self_update_sha256_add(report, chunk.data(), chunk.size());
        left -= bytes;
    }
    struct stat after {};
    return ::fstat(file, &after) == 0 && after.st_size == info.st_size;
}

inline bool AddCueTracks(const fs::path& parent, std::string_view cue, self_update_sha256& hash,
                         std::string_view disc_name, std::string& problem, self_update_sha256* report) {
    if (std::any_of(cue.begin(), cue.end(), [](unsigned char c) {
            return c == 127 || (c < 32 && c != '\t' && c != '\r' && c != '\n');
        })) return false;
    std::set<std::string_view> seen;
    while (!cue.empty()) {
        const auto newline = cue.find('\n');
        auto line = cue.substr(0, newline);
        cue.remove_prefix(line.size() + (newline != cue.npos));
        if (line.size() > kCueMaxLine) return false;
        if (line.ends_with('\r')) line.remove_suffix(1);
        if (line.find('\r') != line.npos) return false;
        const auto command = CueToken(line);
        if (!command) return false;
        if (Lower(*command) != "file") continue;
        const auto filename = CueToken(line);
        const auto mode = CueToken(line);
        if (!filename || !mode || Lower(*mode) != "binary" || filename->find(':') != filename->npos ||
            !ValidRelativePath(*filename)) {
            problem = std::string(disc_name) + " CUE tracks must be BINARY files beside the sheet or in its subfolders.";
            return false;
        }
        if (!seen.insert(*filename).second) continue;
        if (seen.size() > 99) return false;
        const fs::path relative(*filename);
        fs::path directory = parent;
        for (const auto& part : relative.parent_path()) {
            directory /= part;
            std::error_code error;
            if (!fs::is_directory(fs::symlink_status(directory, error)) || error) {
                problem = "The " + std::string(disc_name) + " track folder is missing or linked: " + directory.string();
                return false;
            }
        }
        if (!AddDiscFile(directory / relative.filename(), hash, {}, nullptr, report)) {
            problem = "The " + std::string(disc_name) + " track is missing, empty or unreadable: " + std::string(*filename);
            return false;
        }
    }
    return !seen.empty();
}
} // namespace DiscMedia

// Hash real media in bounded chunks. The emulator streams the original files by path.
inline std::optional<std::array<std::uint8_t, 32>> InspectDiscMedia(const std::filesystem::path& path,
                                                                 System system, std::string& problem,
                                                                 Compatibility::Content* report = nullptr) {
    using namespace DiscMedia;
    const bool playstation = system == System::ps1;
    std::string_view disc_name = "PC Engine CD";
    if (playstation) disc_name = "PlayStation";
    else if (system == System::segacd) disc_name = "Sega CD";
    else if (system == System::saturn) disc_name = "Sega Saturn";
    const auto extension = Lower(path.extension().string());
    self_update_sha256 hash, tracks;
    self_update_sha256_start(&hash);
    if (report && extension == ".cue") self_update_sha256_start(&tracks);
    self_update_sha256_add(&hash, extension.data(), extension.size());
    if (extension == ".cue") {
        std::string cue;
        if (!AddDiscFile(path, hash, {}, &cue) || !AddCueTracks(path.parent_path(), cue, hash, disc_name, problem, report ? &tracks : nullptr)) {
            if (problem.empty()) problem = "The " + std::string(disc_name) + " CUE sheet is unreadable, malformed or contains no tracks.";
            return {};
        }
    } else if (extension == ".chd" || (playstation && extension == ".pbp")) {
        const auto magic = extension == ".chd" ? std::string_view("MComprHD") : std::string_view("\0PBP", 4);
        if (!AddDiscFile(path, hash, magic)) {
            problem = "The " + std::string(disc_name) + " disc image is unreadable or its format does not match its filename.";
            return {};
        }
    } else {
        problem = "Choose a " + std::string(disc_name) + (playstation ? " CUE, CHD or PBP file." : " CUE or CHD file.");
        return {};
    }
    std::array<std::uint8_t, 32> digest;
    self_update_sha256_finish(&hash, digest.data());
    if (report) {
        if (extension == ".cue") {
            report->kind = Compatibility::ContentKind::disc_tracks;
            self_update_sha256_finish(&tracks, report->digest.data());
        } else *report = {Compatibility::ContentKind::disc_image, digest};
    }
    return digest;
}
} // namespace Nightshade::Systems
