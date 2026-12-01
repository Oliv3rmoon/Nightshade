// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "achievement_client.h"
#include <atomic>
#include <chrono>
#include <future>

namespace Nightshade::Achievements {

// The owner polls the client during normal rendering. The worker handles one
// bounded exchange at a time without access to emulator RAM or UI state.
class HttpService {
public:
    explicit HttpService(Client& client) : client_(client) {}
    ~HttpService();
    HttpService(const HttpService&) = delete;
    HttpService& operator=(const HttpService&) = delete;

    void Poll();
    void Drain(std::chrono::milliseconds limit);
    void Stop();

private:
    struct Reply {
        int status{};
        std::string body;
    };

    static Reply Exchange(ServiceRequest request, const std::atomic_bool& stop);

    Client& client_;
    std::atomic_bool stop_{false};
    std::future<Reply> pending_;
    std::uint64_t id_ = 0;
};

} // namespace Nightshade::Achievements
