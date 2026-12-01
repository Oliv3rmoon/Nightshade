// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <cerrno>
#include <cstdint>
#include <fcntl.h>
#include <string>
#include <string_view>
#include <sys/stat.h>
#include <unistd.h>

namespace Nightshade::Network {

inline std::string HttpsOrigin(std::string_view origin) {
    constexpr std::string_view scheme = "https://";
    if (!origin.starts_with(scheme) || origin.size() > 264) return {};
    auto authority = origin.substr(scheme.size());
    if (authority.ends_with('/')) authority.remove_suffix(1);
    const auto separator = authority.find(':');
    const auto host = authority.substr(0, separator);
    if (host.empty() || host.front() == '.' || host.back() == '.' || host.find("..") != host.npos) return {};
    for (const char character : host) {
        if ((character >= '0' && character <= '9') || (character >= 'a' && character <= 'z') ||
            (character >= 'A' && character <= 'Z') || character == '-' || character == '.') continue;
        return {};
    }
    if (separator != authority.npos) {
        const auto port = authority.substr(separator + 1);
        if (port.empty() || port.size() > 5) return {};
        unsigned number = 0;
        for (const char digit : port) {
            if (digit < '0' || digit > '9') return {};
            number = number * 10 + static_cast<unsigned>(digit - '0');
        }
        if (number == 0 || number > 65535) return {};
    }
    return std::string(scheme) + std::string(authority);
}

inline std::string ConfiguredOrigin(const std::string& path) {
    const int file = ::open(path.c_str(), O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
    if (file < 0) return {};
    struct Close { int fd; ~Close() { ::close(fd); } } close{file};
    struct stat status{};
    constexpr std::size_t maximum = 272;
    if (::fstat(file, &status) != 0 || !S_ISREG(status.st_mode) || status.st_size <= 0 ||
        static_cast<std::uintmax_t>(status.st_size) > maximum)
        return {};
    std::array<char, maximum + 1> bytes{};
    std::size_t used = 0;
    while (used < bytes.size()) {
        const auto count = ::read(file, bytes.data() + used, bytes.size() - used);
        if (count < 0 && errno == EINTR) continue;
        if (count < 0) return {};
        if (count == 0) break;
        used += static_cast<std::size_t>(count);
    }
    if (used != static_cast<std::size_t>(status.st_size)) return {};
    auto origin = std::string_view(bytes.data(), used);
    if (origin.ends_with('\n')) origin.remove_suffix(1);
    if (origin.ends_with('\r')) origin.remove_suffix(1);
    return HttpsOrigin(origin);
}

} // namespace Nightshade::Network
