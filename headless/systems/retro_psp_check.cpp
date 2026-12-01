// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#include "diagnostic_psp.h"
#include "native_firmware.h"
#include "retro_session.h"
#include <cassert>
#include <cstring>
#include <dlfcn.h>
#include <filesystem>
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
    assert(argc == 4);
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
    wrong.game_path = (base / "unsupported.PBP").string();
    assert(!session.Open(api, wrong) && session.Error() == Nightshade::Systems::kPspMediaProblem);

    const auto open = [&] {
        const bool started = session.Open(api, launch);
        if (!started) std::cerr << session.Error() << '\n';
        assert(started && session.SaveStatus() == SaveReadiness::unavailable);
    };
    const auto marker = [&](PspMarker value) {
        assert(api.get_memory_size(RETRO_MEMORY_SYSTEM_RAM) >= kPspMinimumWorkRamSize);
        const void* memory = api.get_memory_data(RETRO_MEMORY_SYSTEM_RAM);
        assert(memory);
        return PspWorkMarker(memory, value);
    };
    open();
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
    open();
    for (unsigned i = 0; i < 24; ++i) assert(session.Run());
    assert(marker(PspMarker::ready) == kPspMarkerValue && marker(PspMarker::x) == 240 && marker(PspMarker::beacons) == 0);
    assert(session.Close() && !fs::exists(launch.save_directory));
    dlclose(library);
    std::cout << "PASS: PSP typed ELF session, software video, original audio, Cross and D-pad, no game storage, clean reopen\n";
}
