// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "catalog.h"
#include "directory_fd.h"
#include "file_stamp.h"
#include "libretro/libretro.h"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <span>
#include <utility>

namespace Nightshade::Retro::NesHdPack {

// A null name checks whether the frontend implements this request. A successful
// named read transfers a buffer allocated with malloc to the core.
inline constexpr unsigned kReadFile = RETRO_ENVIRONMENT_PRIVATE | 0x4e53;
inline constexpr std::string_view kOption = "fceumm_hdpacks";
struct Request {
    const char* name;
    void* data;
    std::size_t size;
};

class Reader {
public:
    Reader() = default;
    Reader(const Reader&) = delete;
    Reader& operator=(const Reader&) = delete;
    ~Reader() { Reset(); }

    void Reset() {
        if (root_ >= 0) ::close(std::exchange(root_, -1));
        remaining_encoded_ = 32u << 20;
        remaining_pixels_ = 16u << 20;
    }

    bool Read(const std::string& game_path, Request& request) {
        namespace fs = std::filesystem;
        request.data = nullptr;
        request.size = 0;
        std::string name(request.name);
        std::replace(name.begin(), name.end(), '\\', '/');
        if (name.size() > 512 || !Systems::ValidRelativePath(name) || name.find(':') != name.npos) return false;
        const bool definition = name == "hires.txt", palette = name == "palette.dat";
        const auto extension = fs::path(name).extension().string();
        std::string folded = extension;
        for (auto& c : folded) if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
        if (!definition && !palette && folded != ".png") return false;
        if (root_ < 0) {
            if (!definition) return false;
            const fs::path game(game_path);
            int problem = 0;
            const Directory parent{Systems::OpenDirectoryNoLinks(game.parent_path().string(), problem,
                Systems::DirectoryRootAliases::darwin_temporary)};
            if (parent.fd < 0) return false;
            const auto sibling = game.stem().string() + ".hdpack";
            root_ = ::openat(parent.fd, sibling.c_str(), Systems::kDirectoryFlags);
            if (root_ < 0) return false;
        }

        Directory child{-1};
        int parent = root_;
        std::string_view remainder(name);
        for (std::size_t slash = remainder.find('/'); slash != remainder.npos; slash = remainder.find('/')) {
            const std::string component(remainder.substr(0, slash));
            const int next = ::openat(parent, component.c_str(), Systems::kDirectoryFlags);
            if (next < 0) return false;
            if (child.fd >= 0) ::close(child.fd);
            parent = child.fd = next;
            remainder.remove_prefix(slash + 1);
        }

        const std::string leaf(remainder);
        const Directory file{::openat(parent, leaf.c_str(), O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC)};
        if (file.fd < 0) return false;
        struct stat status{};
        if (::fstat(file.fd, &status) != 0 || status.st_nlink != 1) return false;
        const auto stamp = Systems::FileStamp::FromStat(status);
        const std::size_t limit = definition ? 2u << 20 : palette ? 192 : 8u << 20;
        if (!stamp || !stamp->size || stamp->size > std::min(limit, remaining_encoded_)) return false;
        const auto size = static_cast<std::size_t>(stamp->size);
        std::unique_ptr<void, decltype(&std::free)> data(std::malloc(size), &std::free);
        if (!data) return false;
        auto* bytes = static_cast<std::uint8_t*>(data.get());
        for (std::size_t pos = 0; pos < size;) {
            const auto count = ::read(file.fd, bytes + pos, size - pos);
            if (count < 0 && errno == EINTR) continue;
            if (count <= 0) return false;
            pos += static_cast<std::size_t>(count);
        }
        if (::fstat(file.fd, &status) != 0 || status.st_nlink != 1 || Systems::FileStamp::FromStat(status) != stamp)
            return false;
        if (palette && size != 192) return false;
        if (definition && !ValidDefinition({bytes, size})) return false;
        if (!definition && !palette) {
            const auto pixels = PngPixels({bytes, size});
            if (!pixels || pixels > remaining_pixels_) return false;
            remaining_pixels_ -= pixels;
        }
        remaining_encoded_ -= size;
        request.size = size;
        request.data = data.release();
        return true;
    }

private:
    struct Directory {
        int fd;
        ~Directory() { if (fd >= 0) ::close(fd); }
    };

    static bool ValidDefinition(std::span<const std::uint8_t> bytes) {
        // Bounds the core's decoded tile rules as well as its input size.
        std::size_t lines = 1, length = 0;
        for (const auto byte : bytes) {
            if (byte == '\n') {
                if (++lines > 8192) return false;
                length = 0;
            } else if (!byte || ++length > 4095) {
                return false;
            }
        }
        return true;
    }

    static std::size_t PngPixels(std::span<const std::uint8_t> png) {
        constexpr std::uint8_t signature[]{137, 80, 78, 71, 13, 10, 26, 10};
        if (png.size() < 45 || !std::equal(std::begin(signature), std::end(signature), png.begin())) return 0;
        const auto word = [&](std::size_t at) {
            return std::uint32_t(png[at]) << 24 | std::uint32_t(png[at + 1]) << 16 |
                   std::uint32_t(png[at + 2]) << 8 | png[at + 3];
        };
        constexpr std::uint32_t ihdr = 0x49484452, idat = 0x49444154, iend = 0x49454e44;
        const auto width = word(16), height = word(20);
        if (word(8) != 13 || word(12) != ihdr || !width || !height || width > 4096 || height > 4096) return 0;
        bool image_data = false;
        for (std::size_t at = 33; png.size() - at >= 12;) {
            const auto len = word(at), tag = word(at + 4);
            if (len > png.size() - at - 12 || tag == ihdr) return 0;
            at += 12 + len;
            if (tag == idat) image_data = true;
            if (tag == iend) return !len && image_data && at == png.size() ? std::size_t(width) * height : 0;
        }
        return 0;
    }

    int root_ = -1;
    std::size_t remaining_encoded_ = 32u << 20;
    std::size_t remaining_pixels_ = 16u << 20;
};

} // namespace Nightshade::Retro::NesHdPack
