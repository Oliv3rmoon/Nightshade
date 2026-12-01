// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <sys/stat.h>

namespace Nightshade::Systems {

struct FileStamp {
    std::uintmax_t device = 0, inode = 0, size = 0;
    std::int64_t modified = 0, modified_ns = 0, changed = 0, changed_ns = 0;

    bool operator==(const FileStamp&) const = default;

    static std::optional<FileStamp> Read(const std::string& path, bool follow_links = false) {
        struct stat status{};
        const auto result = follow_links ? ::stat(path.c_str(), &status) : ::lstat(path.c_str(), &status);
        if (result != 0) return {};
        return FromStat(status);
    }

    static std::optional<FileStamp> FromStat(const struct stat& status) {
        if (!S_ISREG(status.st_mode) || status.st_size < 0) return {};
#if defined(__APPLE__)
        const auto modified = status.st_mtimespec;
        const auto changed = status.st_ctimespec;
#else
        const auto modified = status.st_mtim;
        const auto changed = status.st_ctim;
#endif
        return FileStamp{static_cast<std::uintmax_t>(status.st_dev), static_cast<std::uintmax_t>(status.st_ino),
                         static_cast<std::uintmax_t>(status.st_size), modified.tv_sec, modified.tv_nsec,
                         changed.tv_sec, changed.tv_nsec};
    }
};

} // namespace Nightshade::Systems
