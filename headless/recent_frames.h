// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "cover_art.h"
#include "systems/directory_fd.h"
#include <chrono>
#include <dirent.h>

namespace Nightshade::RecentFrames {

inline constexpr unsigned kWidth = 320, kHeight = 180;
inline constexpr std::size_t kImageBytes = 18 + kWidth * kHeight * 3;

inline std::string ProfileDirectory(const std::string& root, std::string_view profile) {
    if (profile.size() != 32 || !std::all_of(profile.begin(), profile.end(), [](char c) {
        return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'F');
    })) return {};
    return root + "/" + std::string(profile);
}

inline std::string FileName(const std::string& game) {
    return CoverArt::Hash(game) + ".tga";
}

inline std::string Current(const std::string& root, std::string_view profile, const std::string& game) {
    const auto folder = ProfileDirectory(root, profile);
    if (folder.empty() || game.empty()) return {};
    int failure = 0;
    const int directory = Systems::OpenDirectoryNoLinks(folder, failure, Systems::DirectoryRootAliases::darwin_temporary);
    if (directory < 0) return {};
    const auto name = FileName(game);
    struct stat status{};
    const bool ready = ::fstatat(directory, name.c_str(), &status, AT_SYMLINK_NOFOLLOW) == 0 &&
        S_ISREG(status.st_mode) && status.st_size == static_cast<off_t>(kImageBytes);
    ::close(directory);
    return ready ? folder + "/" + name : std::string{};
}

enum class PixelOrder { rgba, bgra };

// Fit the emulated pixels in the card, keeping their display aspect. The launcher consumes
// its existing uncompressed TGA format, in one fixed-size image without emulator UI or text.
inline std::vector<std::uint8_t> Encode(std::span<const std::uint8_t> pixels, unsigned width, unsigned height,
                                       double aspect, PixelOrder order = PixelOrder::rgba, bool flip = false) {
    if (width == 0 || height == 0 || width > 4096 || height > 4096 ||
        pixels.size() != std::size_t{width} * height * 4) return {};
    if (!std::isfinite(aspect) || aspect < 0.125 || aspect > 8.0)
        aspect = static_cast<double>(width) / height;
    const unsigned fitted_width = std::max(1u, static_cast<unsigned>(std::min<double>(kWidth, kHeight * aspect)));
    const unsigned fitted_height = std::max(1u, static_cast<unsigned>(std::min<double>(kHeight, kWidth / aspect)));
    std::vector<std::uint8_t> bytes(kImageBytes);
    bytes[2] = 2;
    bytes[12] = kWidth & 0xff; bytes[13] = kWidth >> 8;
    bytes[14] = kHeight & 0xff; bytes[15] = kHeight >> 8;
    bytes[16] = 24; bytes[17] = 0x20;
    const unsigned blue = order == PixelOrder::rgba ? 2 : 0;
    const unsigned red = 2 - blue;
    for (unsigned y = 0; y < fitted_height; ++y) {
        const auto sample_y = (2 * y + 1) * height / (2 * fitted_height);
        const auto source_y = flip ? height - 1 - sample_y : sample_y;
        const auto target_row = (y + (kHeight - fitted_height) / 2) * kWidth + (kWidth - fitted_width) / 2;
        for (unsigned x = 0; x < fitted_width; ++x) {
            const auto source_x = (2 * x + 1) * width / (2 * fitted_width);
            const auto source = (source_y * width + source_x) * 4;
            const auto target = 18 + (target_row + x) * 3;
            bytes[target] = pixels[source + blue];
            bytes[target + 1] = pixels[source + 1];
            bytes[target + 2] = pixels[source + red];
        }
    }
    return bytes;
}

inline bool Publish(const std::string& root, std::string_view profile, const std::string& game,
                    const std::vector<std::string>& recent, std::span<const std::uint8_t> image) {
    const auto folder = ProfileDirectory(root, profile);
    if (folder.empty() || image.size() != kImageBytes || game.empty() ||
        std::find(recent.begin(), recent.end(), game) == recent.end()) return false;
    const auto name = FileName(game);
    std::vector<std::string> keep;
    for (const auto& key : recent) keep.push_back(FileName(key));
    int failure = 0;
    struct Directory { int fd; ~Directory() { if (fd >= 0) ::close(fd); } } directory{
        Systems::OpenDirectoryNoLinks(folder, failure, Systems::DirectoryRootAliases::darwin_temporary,
                                      Systems::DirectoryCreation::missing)};
    if (directory.fd < 0) return false;

    const auto generation = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto staged = name + ".pending-" + std::to_string(::getpid()) + "-" + std::to_string(generation);
    const int file = ::openat(directory.fd, staged.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (file < 0) return false;
    while (!image.empty()) {
        const auto written = ::write(file, image.data(), image.size());
        if (written < 0 && errno == EINTR) continue;
        if (written <= 0) break;
        image = image.subspan(static_cast<std::size_t>(written));
    }
    const bool complete = image.empty() && ::fsync(file) == 0;
    const bool closed = ::close(file) == 0;
    const bool published = complete && closed && ::renameat(directory.fd, staged.c_str(), directory.fd, name.c_str()) == 0;
    if (!published) {
        ::unlinkat(directory.fd, staged.c_str(), 0);
        return false;
    }

    // Thumbnails outside this profile's eight most recent games are disposable. Leave files
    // owned by anything else alone, including files outside this directory.
    const int copy = ::dup(directory.fd);
    if (copy >= 0) {
        if (DIR* entries = ::fdopendir(copy)) {
            while (const auto* item = ::readdir(entries)) {
                const std::string_view filename(item->d_name);
                if (filename.size() != 68 || !filename.ends_with(".tga") ||
                    !std::all_of(filename.begin(), filename.begin() + 64, [](char c) {
                        return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
                    }) || std::find(keep.begin(), keep.end(), filename) != keep.end()) continue;
                ::unlinkat(directory.fd, item->d_name, 0);
            }
            ::closedir(entries);
        } else {
            ::close(copy);
        }
    }
    (void)::fsync(directory.fd);
    return true;
}

} // namespace Nightshade::RecentFrames
