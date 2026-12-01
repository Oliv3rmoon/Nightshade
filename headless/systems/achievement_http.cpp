// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#include "achievement_http.h"

#include "../remote/http.h"
#include <rc_version.h>
#include <chrono>
#include <thread>
#include <utility>
#ifdef PS5_NATIVE
#include "app_version.h"
#endif

namespace Nightshade::Achievements {
namespace {
constexpr std::size_t kMaxResponse = 2u << 20;
#ifdef PS5_NATIVE
constexpr char kUserAgent[] = "Nightshade/" EDEN_APP_VERSION " (PS5) rcheevos/" RCHEEVOS_VERSION_STRING;
#else
constexpr char kUserAgent[] = "Nightshade/0.0.0-host-test rcheevos/" RCHEEVOS_VERSION_STRING;
#endif

struct ResponseBuffer {
    std::string body;
    const std::atomic_bool& stop;
};

int ResponseBegin(void*, int status, std::uint64_t size) {
    return (status < 300 || status >= 400) && size <= kMaxResponse;
}

int ResponseBytes(void* context, const void* bytes, std::size_t size) {
    auto& output = static_cast<ResponseBuffer*>(context)->body;
    if (size > kMaxResponse - output.size()) return 0;
    try { output.append(static_cast<const char*>(bytes), size); }
    catch (const std::bad_alloc&) { return 0; }
    return 1;
}

int Cancelled(void* context) { return static_cast<ResponseBuffer*>(context)->stop.load(); }
} // namespace

HttpService::~HttpService() { Stop(); }

HttpService::Reply HttpService::Exchange(ServiceRequest input, const std::atomic_bool& stop) {
    // The client already validates its endpoint. Check it again at the IO boundary.
    if (stop.load() || input.url != "https://retroachievements.org/dorequest.php" ||
        input.content_type != "application/x-www-form-urlencoded") return {};
    ResponseBuffer output{{}, stop};
    remote_http_request request{};
    request.url = input.url.c_str();
    request.method = "POST";
    request.content_type = input.content_type.c_str();
    request.body = input.body.data();
    request.body_size = input.body.size();
    request.timeout_ms = 12000;
    request.https_only = 1;
    request.no_redirects = 1;
    request.user_agent = kUserAgent;
    request.begin = ResponseBegin;
    request.sink = ResponseBytes;
    request.stop = Cancelled;
    request.user = &output;
    remote_http_result result{};
    const int delivered = remote_http_run(&request, &result);
    for (volatile char* at = input.body.data(); at != input.body.data() + input.body.size(); ++at) *at = 0;
    return delivered == 0 && result.status > 0 ? Reply{result.status, std::move(output.body)} : Reply{};
}

void HttpService::Poll() {
    if (stop_.load()) return;
    if (pending_.valid()) {
        if (pending_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
        Reply response;
        try { response = pending_.get(); }
        catch (const std::exception&) {}
        client_.CompleteRequest(id_, response.status, response.body);
        id_ = 0;
    }
    auto request = client_.TakeRequest();
    if (!request) return;
    id_ = request->id;
    try {
        pending_ = std::async(std::launch::async, [input = std::move(*request), &stop = stop_]() mutable {
            return Exchange(std::move(input), stop);
        });
    } catch (const std::exception&) {
        client_.CompleteRequest(id_, 0, {});
        id_ = 0;
    }
}

void HttpService::Drain(std::chrono::milliseconds limit) {
    const auto until = std::chrono::steady_clock::now() + limit;
    while (!stop_.load() && client_.HasPendingRequests() && std::chrono::steady_clock::now() < until) {
        Poll();
        if (client_.HasPendingRequests()) std::this_thread::sleep_for(std::chrono::milliseconds(4));
    }
}

void HttpService::Stop() {
    stop_.store(true);
    if (!pending_.valid()) return;
    try { (void)pending_.get(); }
    catch (const std::exception&) {}
    client_.CompleteRequest(id_, 0, {});
    id_ = 0;
}

} // namespace Nightshade::Achievements
