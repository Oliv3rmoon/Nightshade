// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "compatibility_report.h"
#include "remote/http.h"
#include "remote/service_origin.h"
#include <atomic>
#include <random>

namespace Nightshade::Compatibility {

inline constexpr std::string_view kReportPath = "/v1/reports";

inline std::string ReportEndpoint(std::string_view origin) {
    auto endpoint = Network::HttpsOrigin(origin);
    if (!endpoint.empty()) endpoint += kReportPath;
    return endpoint;
}

inline std::string ConfiguredEndpoint(const std::string& path) {
    auto endpoint = Network::ConfiguredOrigin(path);
    if (!endpoint.empty()) endpoint += kReportPath;
    return endpoint;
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
