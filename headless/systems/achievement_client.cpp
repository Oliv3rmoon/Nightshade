// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#include "achievement_client.h"
#include "../update_check/self_update_sha256.h"

#include <rc_client.h>
#include <rc_error.h>
#include <algorithm>
#include <deque>
#include <utility>

namespace Nightshade::Achievements {
namespace {
constexpr std::string_view kServiceEndpoint = "https://retroachievements.org/dorequest.php";
constexpr std::size_t kMaxPending = 16;
constexpr std::size_t kMaxBody = 2u << 20;
constexpr char kRequestFailed[] = R"({"Success":false,"Error":"Request unavailable"})";
constexpr rc_api_server_response_t kFailure{kRequestFailed, sizeof(kRequestFailed) - 1, RC_API_SERVER_RESPONSE_CLIENT_ERROR};

bool InputValid(std::string_view input, std::size_t limit) {
    return !input.empty() && input.size() <= limit && input.find('\0') == std::string_view::npos;
}
} // namespace

struct Client::StateData {
    struct Pending {
        std::uint64_t id;
        std::optional<ServiceRequest> request;
        rc_client_server_callback_t callback;
        void* callback_data;
        bool identifies_set;
    };

    explicit StateData(Mode mode) : client(rc_client_create(ReadMemory, Request)) {
        if (!client) return;
        rc_client_set_userdata(client, this);
        rc_client_set_event_handler(client, Event);
        rc_client_set_allow_background_memory_reads(client, 0);
        rc_client_set_hardcore_enabled(client, mode == Mode::hardcore);
    }

    ~StateData() {
        if (!client) return;
        closing = true;
        while (!pending.empty()) {
            auto item = std::move(pending.front());
            pending.pop_front();
            item.callback(&kFailure, item.callback_data);
        }
        rc_client_destroy(client);
    }

    bool OnOwnerThread() const { return owner == std::this_thread::get_id(); }
    bool Playing() const { return OnOwnerThread() && client && state == ServiceState::playing; }

    static StateData& Self(rc_client_t* client) {
        return *static_cast<StateData*>(rc_client_get_userdata(client));
    }

    static std::uint32_t ReadMemory(std::uint32_t address, std::uint8_t* bytes, std::uint32_t count, rc_client_t* client) {
        const auto& self = Self(client);
        if (!self.OnOwnerThread() || !self.memory || !bytes) return 0;
        return self.memory->ReadMemory(address, {bytes, count});
    }

    static void Request(const rc_api_request_t* request, rc_client_server_callback_t callback, void* callback_data,
                        rc_client_t* client) {
        auto& self = Self(client);
        if (self.OnOwnerThread() && !self.closing && self.pending.size() < kMaxPending && request && request->url &&
            request->url == kServiceEndpoint && request->post_data && request->content_type) {
            const std::string_view body(request->post_data), type(request->content_type);
            if (InputValid(body, 16384) && type == "application/x-www-form-urlencoded") {
                try {
                    const auto id = ++self.next_request;
                    ServiceRequest queued{id, std::string(kServiceEndpoint), std::string(type), std::string(body)};
                    self.pending.push_back({id, std::move(queued), callback, callback_data,
                        body.starts_with("r=achievementsets&")});
                    return;
                } catch (const std::bad_alloc&) {
                    // Complete the request locally if it cannot be queued.
                }
            }
        }
        callback(&kFailure, callback_data);
    }

    static void Event(const rc_client_event_t* event, rc_client_t* client) {
        auto& self = Self(client);
        if (!self.OnOwnerThread() || self.closing) return;
        if (event->type == RC_CLIENT_EVENT_RESET) self.needs_reset = true;
        if (event->type == RC_CLIENT_EVENT_ACHIEVEMENT_TRIGGERED && event->achievement && self.awards.size() < 32) {
            const auto& result = *event->achievement;
            if (!result.title) return;
            try { self.awards.push_back({result.id, result.points, std::string(result.title).substr(0, 160)}); }
            catch (const std::bad_alloc&) {}
        }
    }

    static void SignInComplete(int result, const char*, rc_client_t* client, void*) {
        auto& self = Self(client);
        self.state = result == RC_OK ? ServiceState::ready : ServiceState::sign_in_failed;
    }

    static void GameComplete(int result, const char*, rc_client_t* client, void*) {
        auto& self = Self(client);
        const auto* game = rc_client_get_game_info(client);
        if (result == RC_OK && game && game->id && game->console_id == self.console) {
            self.state = ServiceState::playing;
        } else {
            self.state = ServiceState::game_unavailable;
        }
    }

    rc_client_t* client;
    const std::thread::id owner = std::this_thread::get_id();
    const Session* memory = nullptr;
    ServiceState state = ServiceState::signed_out;
    std::deque<Pending> pending;
    std::deque<Award> awards;
    std::uint64_t next_request = 0;
    unsigned console = 0;
    std::optional<Digest> set_revision;
    bool closing = false, needs_reset = false;
};

Client::Client(Mode mode) : data_(std::make_unique<StateData>(mode)) {}
Client::~Client() = default;

ServiceState Client::State() const {
    return data_->OnOwnerThread() ? data_->state : ServiceState::signed_out;
}

bool Client::BeginSignIn(std::string_view username, std::string_view password) {
    auto& data = *data_;
    if (!data.OnOwnerThread() || !data.client ||
        (data.state != ServiceState::signed_out && data.state != ServiceState::sign_in_failed) ||
        !InputValid(username, 128) || !InputValid(password, 512)) return false;
    std::string user(username), secret(password);
    data.state = ServiceState::signing_in;
    rc_client_begin_login_with_password(data.client, user.c_str(), secret.c_str(), StateData::SignInComplete, nullptr);
    for (volatile char* at = secret.data(); at != secret.data() + secret.size(); ++at) *at = 0;
    return data.state != ServiceState::sign_in_failed;
}

bool Client::BeginCartridge(unsigned console, std::span<const std::uint8_t> bytes) {
    return BeginCartridgeHash(console, CartridgeHash(console, bytes));
}

bool Client::BeginCartridgeHash(unsigned console, std::string_view hash) {
    auto& data = *data_;
    if (!data.OnOwnerThread() || !data.client ||
        (data.state != ServiceState::ready && data.state != ServiceState::game_unavailable)) return false;
    if (!console || hash.size() != 32 || hash.find_first_not_of("0123456789abcdef") != std::string_view::npos) return false;
    const std::string terminated_hash(hash);
    if (data.state == ServiceState::game_unavailable) rc_client_unload_game(data.client);
    data.console = console;
    data.set_revision.reset();
    data.state = ServiceState::identifying_game;
    rc_client_begin_load_game(data.client, terminated_hash.c_str(), StateData::GameComplete, nullptr);
    return data.state != ServiceState::game_unavailable;
}

std::optional<Digest> Client::PreparedSet() const {
    if (!data_->OnOwnerThread() || (data_->state != ServiceState::playing &&
        (data_->state != ServiceState::identifying_game || !data_->pending.empty()))) return {};
    return data_->set_revision;
}

std::optional<ServiceRequest> Client::TakeRequest() {
    if (!data_->OnOwnerThread()) return {};
    const auto item = std::find_if(data_->pending.begin(), data_->pending.end(), [](const auto& pending) { return pending.request.has_value(); });
    return item == data_->pending.end() ? std::nullopt : std::exchange(item->request, std::nullopt);
}

bool Client::HasPendingRequests() const { return data_->OnOwnerThread() && !data_->pending.empty(); }

bool Client::CompleteRequest(std::uint64_t id, int status, std::string_view body) {
    if (!data_->OnOwnerThread()) return false;
    auto& pending = data_->pending;
    const auto item = std::find_if(pending.begin(), pending.end(), [id](const auto& request) { return request.id == id && !request.request; });
    if (item == pending.end()) return false;
    const std::string storage(InputValid(body, kMaxBody) ? body : std::string_view{});
    const auto reply = std::move(*item);
    pending.erase(item);
    const rc_api_server_response_t response{storage.c_str(), storage.size(), status};
    const bool valid = status >= 100 && status <= 599 && (body.empty() || !storage.empty());
    if (reply.identifies_set && valid && status >= 200 && status < 300 && !storage.empty()) {
        self_update_sha256 digest;
        self_update_sha256_start(&digest);
        if (const auto* user = rc_client_get_user_info(data_->client); user && user->username) {
            const std::string_view account(user->username);
            self_update_sha256_add(&digest, account.data(), account.size() + 1);
        }
        self_update_sha256_add(&digest, storage.data(), storage.size());
        self_update_sha256_finish(&digest, data_->set_revision.emplace().data());
    }
    reply.callback(valid ? &response : &kFailure, reply.callback_data);
    return true;
}

std::optional<Award> Client::TakeAward() {
    if (!data_->OnOwnerThread() || data_->awards.empty()) return {};
    auto award = std::move(data_->awards.front());
    data_->awards.pop_front();
    return award;
}

bool Client::NeedsReset() const { return data_->Playing() && data_->needs_reset; }
bool Client::CanPause() { return !data_->Playing() || rc_client_can_pause(data_->client, nullptr); }

void Client::Frame(const Session& memory) {
    auto& data = *data_;
    if (!data.OnOwnerThread() || !data.client || data.needs_reset || data.memory ||
        (data.state != ServiceState::identifying_game && data.state != ServiceState::playing)) return;
    data.memory = &memory;
    rc_client_do_frame(data.client);
    data.memory = nullptr;
}

void Client::Idle() {
    if (data_->Playing()) rc_client_idle(data_->client);
}

void Client::Reset() noexcept {
    if (!data_->Playing()) return;
    rc_client_reset(data_->client);
    data_->needs_reset = false;
}

std::size_t Client::ProgressSize() const noexcept {
    return data_->Playing() ? rc_client_progress_size(data_->client) : 0;
}

bool Client::CaptureProgress(std::span<std::uint8_t> bytes) const noexcept {
    return data_->Playing() && rc_client_serialize_progress_sized(data_->client, bytes.data(), bytes.size()) == RC_OK;
}

bool Client::ApplyProgress(std::span<const std::uint8_t> bytes) noexcept {
    return data_->Playing() && rc_client_deserialize_progress_sized(data_->client, bytes.data(), bytes.size()) == RC_OK;
}

} // namespace Nightshade::Achievements
