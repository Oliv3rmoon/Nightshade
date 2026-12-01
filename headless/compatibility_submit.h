// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "compatibility_report.h"
#include "remote/http.h"
#include <atomic>
#include <random>
#include <sys/stat.h>

namespace Nightshade::Compatibility {

inline constexpr std::string_view kReportPath = "/v1/reports";

inline std::string ReportEndpoint(std::string_view origin) {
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
    return std::string(scheme) + std::string(authority) + std::string(kReportPath);
}

inline std::string ConfiguredEndpoint(const std::string& path) {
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
    return ReportEndpoint(origin);
}

inline std::string NewReceipt() {
    constexpr std::string_view digits = "0123456789abcdef";
    std::random_device device;
    std::string token;
    for (int block = 0; block < 4; ++block) {
        const std::uint32_t bytes = device();
        for (int bit = 0; bit < 32; bit += 4) token.push_back(digits[(bytes >> bit) & 0xf]);
    }
    return token == std::string(32, '0') ? std::string{} : token;
}

inline bool Submit(const std::string& endpoint, const std::string& body,
                   const std::string& receipt, const std::atomic<bool>& stop) {
    if (endpoint.empty() || body.empty() || body.size() > kMaxReportBytes || receipt.size() != 32 || stop.load())
        return false;
    struct Transfer { const std::atomic<bool>& stop; std::size_t received = 0; } transfer{stop};
    remote_http_request request{};
    request.url = endpoint.c_str();
    request.timeout_ms = 8000;
    request.body = body.c_str();
    request.body_size = body.size();
    request.content_type = "application/json";
    request.https_only = 1;
    request.no_redirects = 1;
    request.user_agent = "Nightshade/1";
    request.idempotency_key = receipt.c_str();
    request.user = &transfer;
    request.stop = [](void* data) -> int { return static_cast<Transfer*>(data)->stop.load(); };
    request.sink = [](void* data, const void*, std::size_t count) -> int {
        auto& state = *static_cast<Transfer*>(data);
        if (count > kMaxReportBytes - state.received || state.stop.load()) return 0;
        state.received += count;
        return 1;
    };
    remote_http_result result{};
    return remote_http_run(&request, &result) == 0 && result.status == 204;
}

} // namespace Nightshade::Compatibility
