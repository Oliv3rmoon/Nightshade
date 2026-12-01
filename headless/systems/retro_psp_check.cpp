// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#include "diagnostic_psp.h"
#include "homebrew_psp.h"
#include "native_firmware.h"
#include "retro_session.h"
#include <algorithm>
#include <cassert>
#include <cstring>
#include <dlfcn.h>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <iostream>

using namespace Nightshade::Retro;
using namespace Nightshade::Retro::Test;
namespace fs = std::filesystem;

namespace {
struct PspHost final : Host {
    std::uint16_t buttons = 0;
    unsigned frames = 0;
    std::uint32_t center = 0;
    std::uint64_t audible_samples = 0;

    void Video(const Frame& frame) override {
        if (!frame.pixels) return;
        assert(frame.format == RETRO_PIXEL_FORMAT_XRGB8888 && frame.width == 480 &&
               frame.height == 272 && frame.pitch >= frame.width * sizeof(center));
        const auto* pixels = static_cast<const std::uint8_t*>(frame.pixels);
        std::memcpy(&center, pixels + 128 * frame.pitch + 240 * sizeof(center), sizeof(center));
        center &= 0xffffff;
        ++frames;
    }
    void Audio(std::span<const std::int16_t> samples, double rate) override {
        assert(rate == 44100.0 && samples.size() % 2 == 0);
        for (auto sample : samples) if (sample) ++audible_samples;
    }
    void PollInput() override {}
    std::int16_t Input(unsigned port, unsigned device, unsigned index, unsigned id) override {
        if (port || index || device != RETRO_DEVICE_JOYPAD) return 0;
        if (id == RETRO_DEVICE_ID_JOYPAD_MASK) return static_cast<std::int16_t>(buttons);
        return id < 16 && (buttons & (1u << id));
    }
    bool OpenHardware(const retro_hw_render_callback&, const retro_game_geometry&) override {
        assert(false);
        return false;
    }
    void Message(const std::string& text) override { std::cerr << text << '\n'; }
};
}

int main(int argc, char** argv) {
    assert(argc == 4 || argc == 5);
    void* library = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
    if (!library) std::cerr << dlerror() << '\n';
    assert(library);
    Api api{};
#define BIND(name) api.name = reinterpret_cast<decltype(api.name)>(dlsym(library, "retro_" #name)); assert(api.name)
    BIND(api_version); BIND(init); BIND(deinit); BIND(set_environment); BIND(set_video_refresh);
    BIND(set_audio_sample); BIND(set_audio_sample_batch); BIND(set_input_poll); BIND(set_input_state);
    BIND(get_system_info); BIND(get_system_av_info); BIND(set_controller_port_device); BIND(load_game);
    BIND(unload_game); BIND(run); BIND(reset); BIND(serialize_size); BIND(serialize); BIND(unserialize);
    BIND(get_memory_data); BIND(get_memory_size);
#undef BIND

    const fs::path base(argv[2]);
    fs::create_directories(base);
    const auto rom = base / "signal-garden.ELF";
    fs::copy_file(argv[3], rom);
    Launch launch{rom.string(), "nightshade-system:psp:test:signal-garden.ELF", "ppsspp", "host-development",
                  (base / "bios").string(), (base / "saves").string(), {}, (base / "settings").string()};
    launch.save_profile_key = "test-owner";
    PspHost host;
    Session session(host);
    auto unavailable = launch;
    unavailable.game_path = (base / "missing.ELF").string();
    assert(session.InspectOptions(api, unavailable) && !session.Run());
    assert(!session.InspectSnapshotIdentity(api, launch));

    auto wrong = launch;
    wrong.game_key = "nightshade-system:dreamcast:test:signal-garden.ELF";
    assert(!session.Open(api, wrong) && session.Error() == Nightshade::Systems::kPspMediaProblem);
    wrong = launch;
    wrong.game_path = (base / "unsupported.ISO").string();
    assert(!session.Open(api, wrong) && session.Error() == Nightshade::Systems::kPspMediaProblem);

    const auto open = [&](const Launch& game) {
        const bool started = session.Open(api, game);
        if (!started) std::cerr << session.Error() << '\n';
        assert(started && session.SaveStatus() == SaveReadiness::unavailable);
    };
    const auto marker = [&](PspMarker value) {
        assert(api.get_memory_size(RETRO_MEMORY_SYSTEM_RAM) >= kPspMinimumWorkRamSize);
        const void* memory = api.get_memory_data(RETRO_MEMORY_SYSTEM_RAM);
        assert(memory);
        return PspWorkMarker(memory, value);
    };
    open(launch);
    for (unsigned i = 0; i < 90 && (marker(PspMarker::frame) < 16 || !host.audible_samples); ++i)
        assert(session.Run());
    assert(marker(PspMarker::ready) == kPspMarkerValue && host.frames >= 16 && host.audible_samples > 1000);
    const auto inactive = host.center;
    host.buttons = 1u << RETRO_DEVICE_ID_JOYPAD_B;
    for (unsigned i = 0; i < 6; ++i) assert(session.Run());
    assert((marker(PspMarker::buttons) & 0x4000) && marker(PspMarker::beacons) == 1 && host.center != inactive);
    host.buttons = 1u << RETRO_DEVICE_ID_JOYPAD_RIGHT;
    for (unsigned i = 0; i < 6; ++i) assert(session.Run());
    assert((marker(PspMarker::buttons) & 0x20) && marker(PspMarker::x) > 240);
    assert(!session.SaveState(0) && !session.LoadState(0));
    assert(session.SaveRam() && session.SaveRamForExit() && session.Close());
    assert(!fs::exists(launch.save_directory) && !fs::exists(launch.system_directory) && !fs::exists(launch.settings_directory));

    host.buttons = 0;
    open(launch);
    for (unsigned i = 0; i < 24; ++i) assert(session.Run());
    assert(marker(PspMarker::ready) == kPspMarkerValue && marker(PspMarker::x) == 240 && marker(PspMarker::beacons) == 0);
    assert(session.Close() && !fs::exists(launch.save_directory));
    if (argc == 5) {
        std::ifstream input(argv[4], std::ios::binary);
        assert(input);
        const std::vector<std::uint8_t> pbp{std::istreambuf_iterator<char>(input), {}};
        const auto payload = Nightshade::Systems::HomebrewPsp::PbpElfOffset(pbp);
        assert(payload);
        const auto put_word = [](auto& bytes, std::size_t offset, std::uint32_t value) {
            for (unsigned i = 0; i < 4; ++i) bytes.at(offset + i) = static_cast<std::uint8_t>(value >> (i * 8));
        };
        auto package = launch;
        package.game_path = (base / "signal-garden.PBP").string();
        package.game_key = "nightshade-system:psp:test:signal-garden.PBP";
        const auto write = [&](const auto& bytes) {
            std::ofstream out(package.game_path, std::ios::binary);
            out.write(reinterpret_cast<const char*>(bytes.data()), bytes.size());
            out.close();
            assert(out);
        };
        const auto reject = [&](auto mutate) {
            auto bad = pbp;
            mutate(bad);
            write(bad);
            assert(!session.Open(api, package) && session.Error() == Nightshade::Systems::kPspPbpProblem);
            assert(!fs::exists(launch.save_directory) && !fs::exists(launch.system_directory));
        };
        reject([](auto& bad) { bad.resize(39); });
        reject([&](auto& bad) { put_word(bad, 8, 39); });
        reject([&](auto& bad) { put_word(bad, 12, 0xffffffffu); });
        reject([&](auto& bad) { put_word(bad, 32, 40); });
        reject([&](auto& bad) { put_word(bad, 36, *payload); });
        reject([&](auto& bad) { put_word(bad, 40 + 16, 0xffffffffu); });
        reject([&](auto& bad) { put_word(bad, 40 + 8, 20); });
        reject([&](auto& bad) { put_word(bad, 40 + 20 + 8, 0xffffffffu); });
        reject([](auto& bad) {
            // The writer's sorted PARAM.SFO has CATEGORY second. Duplicate that entry at DISC_ID.
            std::copy_n(bad.begin() + 40 + 20 + 16, 16, bad.begin() + 40 + 20 + 32);
        });
        reject([&](auto& bad) { put_word(bad, *payload, 0x5053507eu); });
        reject([&](auto& bad) { bad.at(*payload + 18) = 40; });
        reject([&](auto& bad) {
            const std::array<std::uint8_t, 3> expected_category{'M', 'G', 0};
            const auto category = std::search(bad.begin(), bad.begin() + *payload,
                                              expected_category.begin(), expected_category.end());
            assert(category != bad.begin() + *payload);
            category[0] = 'S';
            category[1] = 'D';
        });
        reject([&](auto& bad) {
            const auto metadata = std::span<const std::uint8_t>(bad).subspan(40);
            const auto values = Nightshade::Systems::ParamSfo::Little(metadata.subspan(12, 4));
            put_word(bad, 40 + values, 0);
        });
        reject([&](auto& bad) {
            bad.resize(*payload + Nightshade::Systems::HomebrewPsp::kMaxElfBytes + 1);
            put_word(bad, 36, bad.size());
        });
        write(pbp);
        fs::resize_file(package.game_path, Nightshade::Systems::HomebrewPsp::kMaxPbpBytes + 1);
        assert(!session.Open(api, package) && session.Error().find("16 MiB") != std::string::npos);

        // A plausible ELF header must still meet the core's full module validator.
        auto invalid_module = pbp;
        invalid_module.at(*payload + 44) = 0;
        invalid_module.at(*payload + 45) = 0;
        assert(Nightshade::Systems::HomebrewPsp::PbpElfOffset(invalid_module) == payload);
        write(invalid_module);
        assert(!session.Open(api, package) && session.Error() == "The emulator could not load this game.");

        write(pbp);
        host.frames = 0;
        host.audible_samples = 0;
        open(package);
        for (unsigned i = 0; i < 24; ++i) assert(session.Run());
        assert(marker(PspMarker::ready) == kPspMarkerValue && host.frames >= 16 && host.audible_samples > 1000);
        host.buttons = 1u << RETRO_DEVICE_ID_JOYPAD_B;
        for (unsigned i = 0; i < 6; ++i) assert(session.Run());
        assert((marker(PspMarker::buttons) & 0x4000) && marker(PspMarker::beacons) == 1);
        assert(session.Close() && !fs::exists(launch.save_directory) && !fs::exists(launch.system_directory) &&
               !fs::exists(launch.settings_directory));
        std::cout << "PASS: typed homebrew PBP boot, table and metadata limits, unsupported payload rejection, no game storage\n";
    }
    dlclose(library);
    std::cout << "PASS: PSP typed ELF session, software video, original audio, Cross and D-pad, no game storage, clean reopen\n";
}
