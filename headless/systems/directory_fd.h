// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <cerrno>
#include <fcntl.h>
#include <string>
#include <string_view>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>

namespace Nightshade::Systems {

inline constexpr int kDirectoryFlags = O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC;
enum class DirectoryRootAliases { none, darwin_temporary };
enum class DirectoryCreation { never, missing };

// Walk a path from the filesystem root. Every opened child stays pinned while
// opening the next component, and no component is opened through a symlink.
inline int OpenDirectoryNoLinks(std::string_view path, int& failure,
                                [[maybe_unused]] DirectoryRootAliases aliases = DirectoryRootAliases::none,
                                DirectoryCreation create = DirectoryCreation::never) {
    failure = EINVAL;
    if (!path.starts_with('/') || path.size() > 4096 || path.find('\0') != path.npos ||
        path.find("/./") != path.npos || path.find("/../") != path.npos ||
        path.ends_with("/.") || path.ends_with("/..")) return -1;

    struct Directory {
        int fd;
        ~Directory() { if (fd >= 0) ::close(fd); }
    } directory{::open("/", kDirectoryFlags)};
    if (directory.fd < 0) { failure = errno; return -1; }
#ifdef __APPLE__
    bool at_root = true;
#endif
    while (!path.empty()) {
        while (!path.empty() && path.front() == '/') path.remove_prefix(1);
        if (path.empty()) break;
        const auto slash = path.find('/');
        const std::string component(path.substr(0, slash));
        int child = ::openat(directory.fd, component.c_str(), kDirectoryFlags);
        int child_error = child < 0 ? errno : 0;
#ifdef __APPLE__
        if (child < 0 && at_root && aliases == DirectoryRootAliases::darwin_temporary &&
            (component == "tmp" || component == "var")) {
            std::array<char, 32> buffer{};
            const auto length = ::readlinkat(directory.fd, component.c_str(), buffer.data(), buffer.size());
            const auto expected = "private/" + component;
            if (length > 0) {
                auto target = std::string_view(buffer.data(), static_cast<std::size_t>(length));
                if (target.starts_with('/')) target.remove_prefix(1);
                if (target == expected) {
                    // Resolve only these fixed system aliases, through real directories.
                    const Directory private_root{::openat(directory.fd, "private", kDirectoryFlags)};
                    child = private_root.fd < 0 ? -1 : ::openat(private_root.fd, component.c_str(), kDirectoryFlags);
                    child_error = child < 0 ? errno : 0;
                }
            }
        }
        at_root = false;
#endif
        if (child < 0 && child_error == ENOENT && create == DirectoryCreation::missing) {
            if (::mkdirat(directory.fd, component.c_str(), 0700) == 0 || errno == EEXIST)
                child = ::openat(directory.fd, component.c_str(), kDirectoryFlags);
            child_error = child < 0 ? errno : 0;
        }
        if (child < 0) { failure = child_error; return -1; }
        ::close(std::exchange(directory.fd, child));
        if (slash == path.npos) break;
        path.remove_prefix(slash + 1);
    }
    failure = 0;
    return std::exchange(directory.fd, -1);
}

} // namespace Nightshade::Systems
