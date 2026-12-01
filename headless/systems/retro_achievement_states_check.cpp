// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#include "diagnostic_nes.h"
#include "presentation.h"
#include "retro_session.h"
#include <rc_consoles.h>
#include <cassert>
#include <dlfcn.h>
#include <filesystem>
#include <fstream>
#include <iostream>

using namespace Nightshade;
using namespace Nightshade::Retro;
namespace fs = std::filesystem;
namespace {

struct TestHost final : Host {
    bool a = false;
    bool observe_playback = false;
    unsigned presented = 0;
    std::size_t audio_samples = 0;
    std::vector<std::uint8_t> frame;
    void Video(const Frame& image) override {
        if (!observe_playback) return;
        ++presented;
        assert(ConvertFrame(image, frame));
    }
    void Audio(std::span<const std::int16_t> samples, double) override { audio_samples += samples.size(); }
    void PollInput() override {}
    std::int16_t Input(unsigned port, unsigned device, unsigned, unsigned id) override {
        if (port || device != RETRO_DEVICE_JOYPAD || !a) return 0;
        if (id == RETRO_DEVICE_ID_JOYPAD_MASK) return 1 << RETRO_DEVICE_ID_JOYPAD_A;
        return id == RETRO_DEVICE_ID_JOYPAD_A;
    }
};

// A deterministic local provider. The original NES ROM writes its A button to
// RAM[2]; the provider records the count of frames for which it saw that value.
struct LocalEvaluator final : Achievements::Evaluator {
    std::uint8_t hits = 0, input = 0;
    unsigned frames = 0, idle = 0, resets = 0, applies = 0, rejects = 0;
    bool reject_capture = false;
    mutable unsigned captures = 0;

    void Frame(const Achievements::Session& memory) override {
        ++frames;
        std::array<std::uint8_t, 1> byte{};
        assert(memory.ReadMemory(2, byte) == byte.size());
        input = byte[0];
        hits += input == 1;
    }
    void Idle() override { ++idle; }
    void Reset() noexcept override { hits = 0; ++resets; }
    std::size_t ProgressSize() const noexcept override { return 1; }
    bool CaptureProgress(std::span<std::uint8_t> output) const noexcept override {
        if (output.size() != 1 || reject_capture) return false;
        ++captures;
        output[0] = hits;
        return true;
    }
    bool ApplyProgress(std::span<const std::uint8_t> input_bytes) noexcept override {
        ++applies;
        if (rejects) {
            --rejects;
            hits = 255; // A failed provider can have changed its working progress.
            return false;
        }
        if (input_bytes.size() != 1) return false;
        hits = input_bytes[0];
        return true;
    }
};

const auto kSetRevision = [] {
    Achievements::Digest digest{};
    digest.fill(7);
    return digest;
}();

decltype(&retro_set_environment) core_set_environment = nullptr;
retro_environment_t frontend_environment = nullptr;
unsigned accepted_maps = 0;
bool Environment(unsigned command, void* data) {
    const auto accepted = frontend_environment(command, data);
    if (accepted && command == RETRO_ENVIRONMENT_SET_MEMORY_MAPS) ++accepted_maps;
    return accepted;
}
void SetEnvironment(retro_environment_t environment) {
    frontend_environment = environment;
    core_set_environment(Environment);
}

bool (*core_unserialize)(const void*, std::size_t) = nullptr;
unsigned reject_core_loads = 0, core_loads = 0;
bool Unserialize(const void* data, std::size_t size) {
    ++core_loads;
    const auto applied = core_unserialize(data, size);
    if (!reject_core_loads) return applied;
    --reject_core_loads;
    return false;
}

Api Bind(void* library) {
    Api api;
#define BIND(name) api.name = reinterpret_cast<decltype(api.name)>(dlsym(library, "retro_" #name)); assert(api.name)
    BIND(api_version); BIND(init); BIND(deinit); BIND(set_environment); BIND(set_video_refresh);
    BIND(set_audio_sample); BIND(set_audio_sample_batch); BIND(set_input_poll); BIND(set_input_state);
    BIND(get_system_info); BIND(get_system_av_info); BIND(set_controller_port_device);
    BIND(load_game); BIND(unload_game); BIND(run); BIND(reset); BIND(serialize_size);
    BIND(serialize); BIND(unserialize); BIND(get_memory_data); BIND(get_memory_size);
#undef BIND
    core_set_environment = api.set_environment;
    api.set_environment = SetEnvironment;
    core_unserialize = api.unserialize;
    api.unserialize = Unserialize;
    return api;
}

void Write(const fs::path& path, const std::vector<std::uint8_t>& bytes) {
    std::ofstream stream(path, std::ios::binary);
    stream.write(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    assert(stream.good());
}
std::vector<std::uint8_t> Read(const fs::path& path) {
    std::ifstream stream(path, std::ios::binary);
    assert(stream.good());
    return {std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>()};
}
bool HasVersion(const std::vector<std::uint8_t>& bytes, std::string_view version) {
    return bytes.size() >= version.size() && std::equal(version.begin(), version.end(), bytes.begin());
}

} // namespace

int main(int argc, char** argv) {
    assert(argc == 3);
    void* library = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
    if (!library) { std::cerr << dlerror() << '\n'; return 1; }
    const auto api = Bind(library);
    const fs::path base = argv[2];
    fs::create_directories(base / "bios");
    Launch launch{(base / "diagnostic.nes").string(), "nightshade-system:nes:test:diagnostic.nes",
        "fceumm", "e0f3086a8104f8fbbe49a2615b10401504a9533f", (base / "bios").string(),
        (base / "saves/player-one").string(), {}, {}, "test-player-one"};
    Write(launch.game_path, Test::DiagnosticNES());
    TestHost host;
    Session session(host);
    const auto cartridge = session.InspectAchievementCartridge(api, launch);
    assert(cartridge && cartridge->console == RC_CONSOLE_NINTENDO &&
           cartridge->service_hash == Achievements::CartridgeHash(cartridge->console, Test::DiagnosticNES()));
    assert(!fs::exists(launch.save_directory) && accepted_maps == 0);
    LocalEvaluator changed_cartridge;
    auto wrong = cartridge->content;
    wrong[0] ^= 1;
    const AchievementLaunch stale{changed_cartridge, cartridge->console, Achievements::Mode::softcore, kSetRevision, wrong};
    assert(!session.Open(api, launch, &stale) && session.Error().find("changed") != std::string::npos);
    assert(!fs::exists(launch.save_directory) && accepted_maps == 0);
    const auto play = [&](bool a, unsigned frames) {
        host.a = a;
        for (unsigned i = 0; i < frames; ++i) assert(session.Run());
    };
    const auto core_input = [&]() {
        assert(api.get_memory_size(RETRO_MEMORY_SYSTEM_RAM) > 2);
        return static_cast<const std::uint8_t*>(api.get_memory_data(RETRO_MEMORY_SYSTEM_RAM))[2];
    };

    assert(session.Open(api, launch) && !accepted_maps);
    play(false, 30);
    assert(session.AllowsSaveStates() && core_input() == 0 && session.SaveState(0));
    const auto legacy = session.SaveBase() + ".state0", path = session.SaveBase() + ".state1";
    const auto newer_path = session.SaveBase() + ".state2";
    assert(HasVersion(Read(legacy), "NSSTATE1"));
    assert(session.Close());

    LocalEvaluator softcore;
    const AchievementLaunch soft{softcore, RC_CONSOLE_NINTENDO, Achievements::Mode::softcore, kSetRevision};
    assert(session.Open(api, launch, &soft) && accepted_maps > 0);
    session.IdleAchievements();
    assert(softcore.idle == 1 && softcore.frames == 0);
    play(false, 30);
    play(true, 4);
    const auto target = softcore.hits;
    assert(target > 0 && softcore.input == 1 && core_input() == 1 && session.SaveState(1));
    const auto saved = Read(path);
    assert(HasVersion(saved, "NSSTATE2"));
    Write(path + ".pending", {9});
    assert(!session.SaveState(1) && Read(path) == saved);
    assert(fs::remove(path + ".pending"));
    softcore.reject_capture = true;
    assert(!session.SaveState(1) && Read(path) == saved);
    softcore.reject_capture = false;

    play(true, 4);
    play(false, 4);
    const auto current = softcore.hits;
    assert(current > target && core_input() == 0);
    auto broken = saved;
    broken[72] -= 1;
    broken[80] += 1; // Same total length, different boundary covered by the NSSTATE2 checksum.
    Write(newer_path, broken);
    const auto before_bad = core_loads;
    assert(!session.LoadState(2) && core_loads == before_bad && !softcore.applies && softcore.hits == current);
    broken = saved;
    broken.back() ^= 1;
    Write(newer_path, broken);
    assert(!session.LoadState(2) && core_loads == before_bad && core_input() == 0);

    reject_core_loads = 1;
    assert(!session.LoadState(1) && core_input() == 0 && softcore.hits == current && !softcore.applies &&
           !session.CanUndoLoadState());
    softcore.rejects = 1;
    const auto previous_captures = softcore.captures;
    assert(!session.LoadState(1) && core_input() == 0 && softcore.hits == current && softcore.applies == 2 &&
           softcore.captures == previous_captures + 1 && !session.CanUndoLoadState());
    assert(session.LoadState(1) && core_input() == 1 && softcore.hits == target && session.CanUndoLoadState());
    softcore.rejects = 1;
    assert(!session.LoadState(1) && softcore.hits == target && session.CanUndoLoadState());
    assert(session.UndoLoadState() && core_input() == 0 && softcore.hits == current && !session.CanUndoLoadState());
    assert(session.LoadState(0) && core_input() == 0 && softcore.resets == 1 && !softcore.hits);
    assert(session.UndoLoadState() && core_input() == 0 && softcore.hits == current);

    softcore.rejects = 2;
    const auto before_disabled = softcore.frames;
    assert(!session.LoadState(1) && core_input() == 0 && !session.CanUndoLoadState());
    play(false, 1);
    assert(softcore.frames == before_disabled && session.SaveRamForExit() && session.Close());
    session.IdleAchievements();
    assert(softcore.idle == 1);

    // The profile and set are independent identities. Session rejects the
    // otherwise valid bundle before asking FCEUmm to apply any bytes.
    for (bool different_profile : {false, true}) {
        auto other_launch = launch;
        auto revision = kSetRevision;
        if (different_profile) other_launch.save_profile_key = "test-player-two";
        else revision[0] ^= 1;
        LocalEvaluator different;
        const AchievementLaunch alternate{different, RC_CONSOLE_NINTENDO, Achievements::Mode::softcore, revision};
        assert(session.Open(api, other_launch, &alternate));
        play(false, 30);
        const auto before = core_loads;
        assert(!session.LoadState(1) && core_loads == before && core_input() == 0 && !different.applies);
        assert(session.Close());
    }

    assert(session.Open(api, launch));
    assert(session.LoadState(1) && core_input() == 1); // Inactive callers can load the core part.
    assert(session.UndoLoadState() && !session.CanUndoLoadState());
    assert(session.Close());

    {
        LocalEvaluator original;
        const AchievementLaunch first{original, RC_CONSOLE_NINTENDO, Achievements::Mode::softcore, kSetRevision};
        assert(session.Open(api, launch, &first));
        play(false, 30);
        play(true, 4);
        const auto hits = original.hits;
        assert(hits > 0 && session.SaveRamForExit() && session.SaveFrameResume() == FrameResume::SaveResult::saved);
        assert(session.Close());
        LocalEvaluator restored;
        const AchievementLaunch next{restored, RC_CONSOLE_NINTENDO, Achievements::Mode::softcore, kSetRevision};
        assert(session.OpenForContinue(api, launch, &next) && restored.hits == hits && core_input() == 1);
        assert(restored.frames == 0 && !session.CanUndoLoadState() && session.Close());
    }

    LocalEvaluator hardcore;
    const AchievementLaunch hard{hardcore, RC_CONSOLE_NINTENDO, Achievements::Mode::hardcore, kSetRevision};
    auto without_profile = launch;
    without_profile.save_profile_key.clear();
    assert(!session.Open(api, without_profile, &hard));
    const AchievementLaunch unsupported{hardcore, UINT32_MAX, Achievements::Mode::hardcore, kSetRevision};
    assert(!session.Open(api, launch, &unsupported));
    assert(!session.OpenForContinue(api, launch, &hard));
    assert(session.Open(api, launch, &hard));
    assert(!session.AllowsSaveStates() && !session.CanUndoLoadState());
    const auto before_hard = core_loads;
    assert(!session.LoadState(0) && !session.LoadState(1) && !session.UndoLoadState() && !session.SaveState(1));
    assert(core_loads == before_hard && Read(path) == saved);
    session.IdleAchievements();
    play(true, 35);
    assert(hardcore.idle == 1 && hardcore.frames == 35 && hardcore.hits > 0);
    assert(session.SaveRamForExit() && session.SaveFrameResume() == FrameResume::SaveResult::unavailable && session.Close());

    // The same original cartridge checks rewind of real CPU, picture and battery data.
    auto timed = launch;
    timed.settings_directory = (base / "playback-settings").string();
    timed.save_directory = (base / "playback-saves").string();
    constexpr auto option = "nightshade_time_controls";
    assert(session.InspectOptions(api, timed));
    const auto settings = session.Options();
    assert(std::any_of(settings.begin(), settings.end(), [&](const auto& value) {
        return value.key == option && value.next_launch == "off";
    }));
    assert(session.Open(api, timed) && !session.TimeControlsEnabled());
    assert(session.SaveOption(option, "on") && !session.TimeControlsEnabled());
    assert(!session.Run(Playback::fast_forward) && !session.RewindFrame() && session.Close());

    LocalEvaluator timed_soft;
    const AchievementLaunch timed_achievements{timed_soft, RC_CONSOLE_NINTENDO, Achievements::Mode::softcore, kSetRevision};
    host.observe_playback = true;
    assert(session.Open(api, timed, &timed_achievements) && session.TimeControlsEnabled());
    assert(session.AllowsPlayback(Playback::fast_forward) && session.AllowsPlayback(Playback::slow_motion) &&
           session.AllowsPlayback(Playback::rewind) && !session.RewindFrame());
    play(false, 40);
    assert(!host.frame.empty());
    const auto original_frame = host.frame;
    const auto timeline_start = timed_soft.hits;
    const auto durable_save = session.SaveBase() + ".srm";
    assert(session.SaveRam());
    const auto original_battery = Read(durable_save);
    const auto audio_before = host.audio_samples;
    host.a = true;
    for (unsigned frame = 0; frame < 3; ++frame) assert(session.Run(Playback::fast_forward));
    assert(session.Run(Playback::slow_motion));
    assert(host.audio_samples == audio_before && timed_soft.frames == 44 && timed_soft.hits > timeline_start && core_input() == 1);
    const auto presented = host.presented;
    assert(session.RewindFrame() && timed_soft.frames == 44 && core_input() == 0 && timed_soft.hits == timeline_start);
    assert(host.presented == presented + 1 && host.frame == original_frame && host.audio_samples == audio_before);
    assert(Read(durable_save) == original_battery);
    assert(static_cast<const std::uint8_t*>(api.get_memory_data(RETRO_MEMORY_SAVE_RAM))[1] == original_battery[1]);
    assert(session.SaveState(2));
    play(true, 8);
    assert(host.audio_samples > audio_before && session.LoadState(2) && !session.RewindFrame());
    assert(session.CanUndoLoadState() && session.UndoLoadState() && !session.RewindFrame());
    play(false, 8);
    play(true, 4);
    const auto before_rejected = timed_soft.hits;
    timed_soft.rejects = 1;
    assert(!session.RewindFrame() && !session.ShutdownRequested() && core_input() == 1 && timed_soft.hits == before_rejected);
    assert(!session.AllowsPlayback(Playback::rewind) && session.Close());

    LocalEvaluator timed_hard;
    const AchievementLaunch timed_ranked{timed_hard, RC_CONSOLE_NINTENDO, Achievements::Mode::hardcore, kSetRevision};
    assert(session.Open(api, timed, &timed_ranked));
    assert(session.AllowsPlayback(Playback::fast_forward) && !session.AllowsPlayback(Playback::slow_motion) &&
           !session.AllowsPlayback(Playback::rewind));
    assert(!session.Run(Playback::slow_motion) && !session.RewindFrame() && !timed_hard.frames && !timed_hard.captures);
    assert(session.Run(Playback::fast_forward) && session.Run(Playback::fast_forward));
    assert(timed_hard.frames == 2 && !timed_hard.captures && session.Close());
    std::cout << "PASS: opt-in FCEUmm playback, muted speed changes, bounded rewind of frame, battery and progress, rollback and Hardcore\n";
    dlclose(library);
    std::cout << "PASS: FCEUmm achievement frame/idle, atomic state formats, matching progress, rollback, Undo and Hardcore\n";
}
