// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "achievement_session.h"
#include <memory>
#include <string_view>

namespace Nightshade::Achievements {

struct ServiceRequest {
    std::uint64_t id{};
    std::string url;
    std::string content_type;
    std::string body;
};

enum class ServiceState { signed_out, signing_in, ready, identifying_game, playing, sign_in_failed, game_unavailable };

struct Award {
    std::uint32_t id{};
    std::uint32_t points{};
    std::string title;
};

// Create, poll and destroy on the emulation owner thread. The caller can move
// a request to an IO worker and posts its response back on the owner thread.
// Credentials are supplied explicitly and remain in memory for this client.
class Client final : public Evaluator {
public:
    explicit Client(Mode mode);
    ~Client() override;
    Client(const Client&) = delete;
    Client& operator=(const Client&) = delete;

    ServiceState State() const;
    bool BeginSignIn(std::string_view username, std::string_view password);
    bool BeginCartridge(unsigned console, std::span<const std::uint8_t> bytes);
    bool BeginCartridgeHash(unsigned console, std::string_view hash);
    std::optional<Digest> PreparedSet() const;
    std::optional<ServiceRequest> TakeRequest();
    bool HasPendingRequests() const;
    bool CompleteRequest(std::uint64_t id, int status, std::string_view body);
    std::optional<Award> TakeAward();
    bool NeedsReset() const;
    bool CanPause();

    void Frame(const Session& memory) override;
    void Idle() override;
    void Reset() noexcept override;
    std::size_t ProgressSize() const noexcept override;
    bool CaptureProgress(std::span<std::uint8_t> bytes) const noexcept override;
    bool ApplyProgress(std::span<const std::uint8_t> bytes) noexcept override;

private:
    struct StateData;
    std::unique_ptr<StateData> data_;
};

} // namespace Nightshade::Achievements
