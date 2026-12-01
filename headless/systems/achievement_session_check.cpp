// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#include "achievement_session.h"
#include "achievement_client.h"
#include "achievement_http.h"
#include "diagnostic_nes.h"
#include "../remote/http.h"
#include <rc_consoles.h>
#include <rc_runtime.h>
#include <algorithm>
#include <cassert>
#include <chrono>
#include <iostream>
#include <thread>

using namespace Nightshade::Achievements;

namespace {
enum class MockReply { login, redirect, oversize };
std::atomic<MockReply> mock_reply = MockReply::login;
constexpr std::string_view kLocalLogin = R"({"Success":true,"User":"fixture","Token":"in-process-only","Score":0,"Messages":0,"Permissions":1})";
}

extern "C" int remote_http_run(const remote_http_request* request, remote_http_result* result) {
    assert(request && result && request->https_only && request->no_redirects);
    assert(std::string_view(request->url) == "https://retroachievements.org/dorequest.php");
    assert(std::string_view(request->user_agent).starts_with("Nightshade/"));
    assert(std::string_view(request->method) == "POST" && request->timeout_ms == 12000);
    assert(std::string_view(request->content_type) == "application/x-www-form-urlencoded");
    assert(std::string_view(request->body, request->body_size).starts_with("r=login2&"));
    if (mock_reply == MockReply::redirect) {
        result->status = 307;
        assert(!request->begin(request->user, result->status, 0));
        return -1;
    }
    result->status = 200;
    if (mock_reply == MockReply::oversize) {
        assert(!request->begin(request->user, result->status, (2u << 20) + 1));
        return -1;
    }
    assert(request->begin(request->user, result->status, kLocalLogin.size()));
    assert(request->sink(request->user, kLocalLogin.data(), 7));
    assert(request->sink(request->user, kLocalLogin.data() + 7, kLocalLogin.size() - 7));
    return 0;
}

namespace {

void CheckHttpService() {
    for (const auto reply : {MockReply::login, MockReply::redirect, MockReply::oversize}) {
        mock_reply = reply;
        Client client(Mode::softcore);
        HttpService service(client);
        assert(client.BeginSignIn("fixture", "local-fictional-value"));
        service.Drain(std::chrono::seconds(1));
        assert(client.State() == (reply == MockReply::login ? ServiceState::ready : ServiceState::sign_in_failed));
        service.Stop();
    }
}

void CheckServiceQueue() {
    Client client(Mode::softcore);
    assert(client.State() == ServiceState::signed_out && !client.TakeRequest());
    assert(!client.BeginSignIn({}, "fixture"));
    assert(client.BeginSignIn("local-player", "fictional-value"));
    assert(client.State() == ServiceState::signing_in && !client.BeginSignIn("other", "fictional-value"));
    std::thread invalid_owner([&] { assert(!client.TakeRequest()); });
    invalid_owner.join();
    const auto first = client.TakeRequest();
    assert(first && first->url == "https://retroachievements.org/dorequest.php" &&
           first->content_type == "application/x-www-form-urlencoded" && first->body.starts_with("r=login2&"));
    assert(!client.TakeRequest() && !client.CompleteRequest(first->id + 1, 200, "{}"));
    assert(client.CompleteRequest(first->id, 200, std::string((2u << 20) + 1, ' ')));
    assert(client.State() == ServiceState::sign_in_failed && !client.CompleteRequest(first->id, 200, "{}"));

    assert(client.BeginSignIn("local-player", "fictional-value"));
    const auto second = client.TakeRequest();
    assert(second && second->id > first->id);
    assert(client.CompleteRequest(second->id, 200,
        R"({"Success":true,"User":"local-player","Token":"fixture-session","Score":0,"SoftcoreScore":0,"Messages":0,"Permissions":1})"));
    assert(client.State() == ServiceState::ready && !client.TakeRequest());

    auto rom = Nightshade::Retro::Test::DiagnosticNES();
    assert(client.BeginCartridge(RC_CONSOLE_NINTENDO, rom));
    const auto game = client.TakeRequest();
    assert(game && game->body.starts_with("r=achievementsets&") && client.State() == ServiceState::identifying_game);
    assert(client.CompleteRequest(game->id, 404, R"({"Success":false,"Error":"Fixture absent","Code":"not_found","Status":404})"));
    assert(client.State() == ServiceState::game_unavailable && client.CanPause() && !client.TakeAward() && !client.PreparedSet());

    rom.back() ^= 1; // Try a different original cartridge after the first hash was marked unknown.
    assert(client.BeginCartridge(RC_CONSOLE_NINTENDO, rom));
    const auto identified = client.TakeRequest();
    assert(identified && identified->body.starts_with("r=achievementsets&"));
    const auto game_data = std::string(R"({"Success":true,"GameId":82,"Title":"Local Orchard","ConsoleId":)") +
        std::to_string(RC_CONSOLE_NINTENDO) + R"(,"ImageIconUrl":"https://media.retroachievements.org/Images/00000.png",
        "RichPresenceGameId":82,"RichPresencePatch":"","Sets":[{"AchievementSetId":51,"GameId":82,
        "Title":"Orchard basics","Type":"core","ImageIconUrl":"https://media.retroachievements.org/Images/00000.png",
        "Achievements":[{"ID":217,"Title":"Harvest one","Description":"Collect the first local marker", "Flags":3,"Points":5,
        "MemAddr":"0xH0002=7","Author":"fixture-author","BadgeName":"00000","Created":10,"Modified":11}],"Leaderboards":[]}]})";
    assert(client.CompleteRequest(identified->id, 200, game_data));
    assert(!client.PreparedSet());
    const auto begin = client.TakeRequest();
    assert(begin && begin->body.starts_with("r=startsession&"));
    assert(client.CompleteRequest(begin->id, 200, R"({"Success":true,"ServerNow":12,"Unlocks":[],"HardcoreUnlocks":[]})"));
    const auto set = client.PreparedSet();
    assert(client.State() == ServiceState::identifying_game && set);

    static std::array<std::uint8_t, 32> fixture_memory{};
    const CoreMemory memory{[](unsigned id) -> void* { return id == RETRO_MEMORY_SYSTEM_RAM ? fixture_memory.data() : nullptr; },
                            [](unsigned id) { return id == RETRO_MEMORY_SYSTEM_RAM ? fixture_memory.size() : std::size_t{}; }};
    Identity identity{};
    identity.content[0] = 1;
    identity.scope[0] = 2;
    identity.set = *set;
    Session session(client, RC_CONSOLE_NINTENDO, Mode::softcore, identity);
    assert(session.EndFrame(memory) && !client.TakeAward());
    assert(client.State() == ServiceState::playing && !client.NeedsReset() && client.CanPause() && client.PreparedSet() == set);
    for (unsigned frame = 0; frame < 3; ++frame) assert(session.EndFrame(memory) && !client.TakeAward());
    fixture_memory[2] = 7;
    for (unsigned frame = 0; frame < 3; ++frame) assert(session.EndFrame(memory));
    const auto award = client.TakeAward();
    assert(award && award->id == 217 && award->points == 5 && award->title == "Harvest one");
    assert(!client.TakeAward() && session.SaveProgress());
    const auto submitted = client.TakeRequest();
    assert(submitted && submitted->body.starts_with("r=awardachievement&"));
    assert(client.CompleteRequest(submitted->id, 200, R"({"Success":true,"AchievementID":217,"Score":0,"SoftcoreScore":5})"));

    Client closing(Mode::hardcore);
    assert(closing.BeginSignIn("another-local-player", "fictional-value") && closing.TakeRequest());
}

std::array<std::uint8_t, 32> ram{};
std::array<std::uint8_t, 32> replacement{};
std::uint8_t* core_ram = ram.data();
void* MemoryData(unsigned id) { return id == RETRO_MEMORY_SYSTEM_RAM ? core_ram : nullptr; }
std::size_t MemorySize(unsigned id) { return id == RETRO_MEMORY_SYSTEM_RAM ? ram.size() : 0; }
constexpr CoreMemory core{MemoryData, MemorySize};

// Original local achievement set and service simulation. rc_runtime evaluates
// the condition, while the fixture records the resulting award in memory.
class LocalSet final : public Evaluator {
public:
    LocalSet() {
        rc_runtime_init(&runtime_);
        assert(rc_runtime_activate_achievement(&runtime_, 1, "0xH0002=1.3.", nullptr, 0) == RC_OK);
    }
    ~LocalSet() override { rc_runtime_destroy(&runtime_); }

    void Frame(const Session& memory) override {
        assert(!receiver);
        receiver = this;
        ++frames;
        std::array<std::uint8_t, 8> bytes;
        bytes.fill(99);
        assert(memory.ReadMemory(30, bytes) == 2 && bytes[2] == 99);
        assert(!memory.ReadMemory(UINT32_MAX, bytes));
        reading = &memory;
        rc_runtime_validate_addresses(&runtime_, Event, Validate);
        rc_runtime_do_frame(&runtime_, Event, Peek, nullptr, nullptr);
        if (check_thread) {
            std::thread worker([&] {
                std::array<std::uint8_t, 1> other{};
                assert(!memory.ReadMemory(0, other));
            });
            worker.join();
        }
        reading = nullptr;
        receiver = nullptr;
    }
    void Idle() override { ++idles; }
    void Reset() noexcept override { ++resets; rc_runtime_reset(&runtime_); }
    std::size_t ProgressSize() const noexcept override {
        return oversized ? Session::kMaxProgress + 1 : rc_runtime_progress_size(&runtime_, nullptr);
    }
    bool CaptureProgress(std::span<std::uint8_t> bytes) const noexcept override {
        return rc_runtime_serialize_progress_sized(bytes.data(), static_cast<std::uint32_t>(bytes.size()),
                                                  &runtime_, nullptr) == RC_OK;
    }
    bool ApplyProgress(std::span<const std::uint8_t> bytes) noexcept override {
        ++applies;
        if (rejects) {
            --rejects;
            rc_runtime_reset(&runtime_);
            return false;
        }
        return rc_runtime_deserialize_progress_sized(&runtime_, bytes.data(),
            static_cast<std::uint32_t>(bytes.size()), nullptr) == RC_OK;
    }

    unsigned frames = 0, idles = 0, resets = 0, awards = 0, applies = 0, rejects = 0;
    bool check_thread = false, oversized = false;
private:
    static inline thread_local LocalSet* receiver = nullptr;
    static inline thread_local const Session* reading = nullptr;
    rc_runtime_t runtime_{};

    static void RC_CCONV Event(const rc_runtime_event_t* event) {
        if (event->type == RC_RUNTIME_EVENT_ACHIEVEMENT_TRIGGERED) {
            assert(receiver && event->id == 1);
            ++receiver->awards;
        }
    }
    static int RC_CCONV Validate(std::uint32_t address) {
        std::array<std::uint8_t, 1> data{};
        return reading && reading->ReadMemory(address, data) == data.size();
    }
    static std::uint32_t RC_CCONV Peek(std::uint32_t address, std::uint32_t size, void*) {
        std::array<std::uint8_t, 4> data{};
        if (size > data.size() || !reading || reading->ReadMemory(address, std::span(data).first(size)) != size) return 0;
        std::uint32_t value = 0;
        for (unsigned i = 0; i < size; ++i) value |= std::uint32_t{data[i]} << (8 * i);
        return value;
    }
};

Identity FixtureIdentity() {
    Identity identity{};
    identity.content.fill(1);
    identity.scope.fill(2);
    identity.set.fill(3);
    return identity;
}
}

int main() {
    std::vector<std::uint8_t> cartridge(16 + 16 * 1024);
    std::copy_n("NES\x1a", 4, cartridge.begin());
    cartridge[4] = 1;
    cartridge[16] = 0x8d;
    const auto game_hash = CartridgeHash(RC_CONSOLE_NINTENDO, cartridge);
    assert(game_hash == "c091d9e25762b9108185d96b5808ed77");
    assert(CartridgeHash(RC_CONSOLE_NINTENDO, std::span(cartridge).subspan(16)) == game_hash);
    cartridge[16] ^= 1;
    assert(CartridgeHash(RC_CONSOLE_NINTENDO, cartridge) != game_hash);
    assert(CartridgeHash(0, cartridge).empty());

    const auto identity = FixtureIdentity();
    LocalSet provider;
    Session game(provider, RC_CONSOLE_NINTENDO, Mode::softcore, identity);
    std::array<std::uint8_t, 1> outside{};
    assert(!game.ReadMemory(0, outside));
    game.Idle();
    assert(provider.idles == 1 && !provider.frames);
    provider.check_thread = true;
    assert(game.EndFrame(core) && provider.frames == 1 && !provider.awards);
    replacement[2] = 1;
    core_ram = replacement.data();
    assert(game.EndFrame(core) && !provider.awards); // Fresh core pointer and the first hit.
    const auto first_hit = game.SaveProgress();
    assert(first_hit);

    LocalSet resumed_provider;
    Session resumed(resumed_provider, RC_CONSOLE_NINTENDO, Mode::softcore, identity);
    auto broken = *first_hit;
    broken.back() ^= 1;
    assert(resumed.RestoreProgress(broken) == ProgressResult::invalid && !resumed_provider.applies);
    assert(resumed.RestoreProgress(std::span(*first_hit).first(first_hit->size() - 1)) == ProgressResult::invalid);
    for (auto field : {&Identity::content, &Identity::scope, &Identity::set}) {
        auto wrong_identity = identity;
        (wrong_identity.*field)[0] ^= 1;
        Session other(resumed_provider, RC_CONSOLE_NINTENDO, Mode::softcore, wrong_identity);
        assert(other.RestoreProgress(*first_hit) == ProgressResult::invalid && !resumed_provider.applies);
    }
    assert(resumed.RestoreProgress(*first_hit) == ProgressResult::restored);
    assert(resumed.EndFrame(core) && !resumed_provider.awards);
    assert(resumed.EndFrame(core) && resumed_provider.awards == 1);
    assert(resumed.EndFrame(core) && resumed_provider.awards == 1);

    assert(game.EndFrame(core) && !provider.awards); // Second hit, distinct from first_hit.
    const auto checkpoint = game.SaveProgress();
    assert(checkpoint && checkpoint != first_hit);
    provider.rejects = 1;
    assert(game.RestoreProgress(*first_hit) == ProgressResult::rejected && game.SaveProgress() == checkpoint);
    provider.oversized = true;
    assert(!game.SaveProgress() && game.RestoreProgress(*first_hit) == ProgressResult::unavailable);
    provider.oversized = false;
    provider.rejects = 2;
    assert(game.RestoreProgress(*first_hit) == ProgressResult::disabled && !game.EndFrame(core));

    LocalSet mapped_provider;
    Session mapped(mapped_provider, RC_CONSOLE_NINTENDO, Mode::softcore, identity);
    retro_memory_descriptor descriptor{RETRO_MEMDESC_SYSTEM_RAM, ram.data(), 0, 0, 0, 0, ram.size(), nullptr};
    assert(!mapped.SetMemoryMap({&descriptor, static_cast<unsigned>(Session::kMaxDescriptors + 1)}));
    assert(!mapped.EndFrame({}));
    assert(mapped.SetMemoryMap({&descriptor, 1}));
    descriptor.ptr = nullptr; // The core owns the descriptor array, which may be temporary.
    assert(mapped.EndFrame({}) && !mapped_provider.awards);
    ram[2] = 1;
    assert(mapped.EndFrame({}) && mapped.EndFrame({}) && mapped.EndFrame({}) && mapped_provider.awards == 1);
    mapped.Reset();
    assert(mapped_provider.resets == 1);
    assert(!mapped.ReadMemory(0, outside));
    mapped.Stop();
    assert(!mapped.EndFrame(core) && !mapped.SaveProgress());

    LocalSet hardcore_provider;
    Session hardcore(hardcore_provider, RC_CONSOLE_NINTENDO, Mode::hardcore, identity);
    for (const auto action : {Action::save_state, Action::load_state, Action::undo_state, Action::rewind,
                              Action::cheat, Action::slow_motion, Action::frame_advance})
        assert(!hardcore.Allows(action));
    assert(hardcore.Allows(Action::battery_save) && hardcore.Allows(Action::fast_forward));
    assert(!hardcore.SaveProgress() && hardcore.RestoreProgress(*first_hit) == ProgressResult::unavailable);
    assert(hardcore.EndFrame(core));
    hardcore.Stop();
    assert(!hardcore.Allows(Action::save_state));
    CheckServiceQueue();
    CheckHttpService();
    std::cout << "PASS: pinned rcheevos cartridge hash, frame-scoped memory, local awards, progress integrity and rollback, hardcore gating\n";
    std::cout << "PASS: synthetic account, game, and award exchange; owner-thread replies, body caps and strict HTTPS transport\n";
}
