// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "file_stamp.h"
#include "homebrew_vita.h"

#include <cstring>
#include <dirent.h>
#include <map>
#include <memory>
#include <new>

namespace Nightshade::Systems::HomebrewVita {

class FolderPackage {
public:
    explicit FolderPackage(std::vector<std::uint8_t>& bytes) : bytes_(bytes) {}
    FolderPackage(const FolderPackage&) = delete;
    FolderPackage& operator=(const FolderPackage&) = delete;
    ~FolderPackage() { if (zip_.m_pState) mz_zip_writer_end(&zip_); }

    bool Write(const std::filesystem::path& path) {
        int error = 0;
        const File root(OpenDirectoryNoLinks(path.native(), error));
        if (root.fd < 0) return false;
        bytes_.clear();
        zip_.m_pIO_opaque = this;
        zip_.m_pWrite = [](void* context, mz_uint64 offset, const void* data, std::size_t count) -> std::size_t {
            auto& bytes = static_cast<FolderPackage*>(context)->bytes_;
            if (offset > kMaxPackageBytes || count > kMaxPackageBytes - offset) return 0;
            try {
                bytes.resize(std::max(bytes.size(), static_cast<std::size_t>(offset) + count));
            } catch (const std::bad_alloc&) {
                return 0;
            }
            if (count) std::memcpy(bytes.data() + offset, data, count);
            return count;
        };
        return mz_zip_writer_init(&zip_, 0) && AddDirectory(root.fd, {}, {}, 0) &&
            mz_zip_writer_finalize_archive(&zip_);
    }

private:
    bool AddDirectory(int directory, const std::string& prefix, const std::string& folded_prefix, unsigned depth) {
        constexpr unsigned max_depth = 32;
        if (depth == max_depth) return false;
        const auto iterator = ::openat(directory, ".", kDirectoryFlags);
        if (iterator < 0) return false;
        const auto close_directory = [](DIR* entries) { ::closedir(entries); };
        const std::unique_ptr<DIR, decltype(close_directory)> entries(::fdopendir(iterator), close_directory);
        if (!entries) { ::close(iterator); return false; }

        // Sort entries for stable package bytes and reject case collisions within each directory.
        std::map<std::string, std::string> children;
        for (;;) {
            errno = 0;
            const auto* child = ::readdir(entries.get());
            if (!child) {
                if (errno) return false;
                break;
            }
            const std::string_view name(child->d_name);
            if (name == "." || name == "..") continue;
            if (++count_ > kMaxPackageEntries || prefix.size() + name.size() > kMaxPackagePath ||
                !ValidRelativePath(name) || name.find(':') != name.npos) return false;
            if (!children.try_emplace(FoldPackagePath(name), name).second) return false;
        }
        for (const auto& [folded_name, name] : children) {
            const std::string relative = prefix + name;
            const std::string folded = folded_prefix + folded_name;
            if (ReservedPackagePath(folded)) return false;
            struct stat status{};
            if (::fstatat(directory, name.c_str(), &status, AT_SYMLINK_NOFOLLOW) != 0) return false;
            if (S_ISDIR(status.st_mode)) {
                const File child(::openat(directory, name.c_str(), kDirectoryFlags));
                struct stat opened{};
                if (child.fd < 0 || ::fstat(child.fd, &opened) != 0 || opened.st_dev != status.st_dev ||
                    opened.st_ino != status.st_ino ||
                    !AddMember(relative + '/', nullptr, 0) || !AddDirectory(child.fd, relative + '/', folded + '/', depth + 1))
                    return false;
            } else if (!AddFile(directory, name, relative, status)) {
                return false;
            }
        }
        return true;
    }

    bool AddFile(int directory, const std::string& name, const std::string& relative, const struct stat& status) {
        const auto stamp = FileStamp::FromStat(status);
        if (!stamp || status.st_nlink != 1 || stamp->size > remaining_ ||
            (relative == "eboot.bin" && stamp->size > kMaxExecutableBytes) ||
            (relative == "sce_sys/param.sfo" && stamp->size > kMaxSfoBytes)) return false;
        const File file(::openat(directory, name.c_str(), kReadFlags));
        const auto matches = [&] {
            struct stat opened{};
            return file.fd >= 0 && ::fstat(file.fd, &opened) == 0 && opened.st_nlink == 1 &&
                FileStamp::FromStat(opened) == stamp;
        };
        if (!matches()) return false;
        remaining_ -= static_cast<std::size_t>(stamp->size);
        return AddMember(relative, &file, stamp->size) && matches();
    }

    bool AddMember(const std::string& name, const File* file, std::uint64_t size) {
        struct Source { const File* file; std::uint64_t size; } source{file, size};
        const auto read = [](void* context, mz_uint64 offset, void* data, std::size_t count) -> std::size_t {
            const auto& source = *static_cast<Source*>(context);
            if (offset > source.size) return count + 1;
            const auto available = static_cast<std::size_t>(std::min<std::uint64_t>(count, source.size - offset));
            // miniz treats an overlong result as an error and zero as end of file.
            return !available || source.file->Read(offset, {static_cast<std::uint8_t*>(data), available}) ?
                available : count + 1;
        };
        constexpr unsigned flags = static_cast<unsigned>(MZ_DEFAULT_LEVEL) | MZ_ZIP_FLAG_WRITE_HEADER_SET_SIZE;
        return mz_zip_writer_add_read_buf_callback(&zip_, name.c_str(), read, &source, size,
            nullptr, nullptr, 0, flags, nullptr, 0, nullptr, 0);
    }

    std::vector<std::uint8_t>& bytes_;
    mz_zip_archive zip_{};
    std::size_t count_ = 0;
    std::size_t remaining_ = kMaxUnpackedBytes;
};

} // namespace Nightshade::Systems::HomebrewVita
