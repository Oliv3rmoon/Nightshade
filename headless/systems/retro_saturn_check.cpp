// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#include "diagnostic_saturn.h"
#include "retro_inspect_check.h"
#include <array>
#include <cassert>
#include <cstring>
#include <dlfcn.h>

using namespace Nightshade::Retro;
using namespace Nightshade::Retro::Test;
namespace fs = std::filesystem;

namespace {
bool Red(std::uint32_t p) { return ((p >> 16) & 255) > 140 && ((p >> 8) & 255) < 90 && (p & 255) < 90; }
bool Green(std::uint32_t p) { return ((p >> 16) & 255) < 90 && ((p >> 8) & 255) > 140 && (p & 255) < 90; }
bool Blue(std::uint32_t p) { return ((p >> 16) & 255) < 90 && ((p >> 8) & 255) < 90 && (p & 255) > 140; }
bool Yellow(std::uint32_t p) { return ((p >> 16) & 255) > 140 && ((p >> 8) & 255) > 140 && (p & 255) < 90; }

struct SaturnHost final : Host {
    unsigned frames = 0, signed_transitions = 0;
    std::uint32_t top = 0, bottom = 0;
    std::uint64_t audio_energy = 0;
    int previous_sign = 0;
    std::array<std::uint16_t, 2> buttons{};

    void Video(const Frame& frame) override {
        if (!frame.pixels) return;
        assert(frame.format == RETRO_PIXEL_FORMAT_XRGB8888 && frame.width >= 256 && frame.height >= 192);
        assert(frame.pitch >= frame.width * sizeof(top));
        const auto* pixels = static_cast<const std::uint8_t*>(frame.pixels) + frame.width / 2 * sizeof(top);
        std::memcpy(&top, pixels + (frame.height / 4) * frame.pitch, sizeof(top));
        std::memcpy(&bottom, pixels + (frame.height * 3 / 4) * frame.pitch, sizeof(bottom));
        ++frames;
    }
    void Audio(std::span<const std::int16_t> samples, double rate) override {
        assert(rate == 44100.0 && samples.size() % 2 == 0);
        for (std::size_t i = 0; i < samples.size(); i += 2) {
            const int left = samples[i], right = samples[i + 1];
            audio_energy += std::abs(left) + std::abs(right);
            const int sign = left > 500 ? 1 : left < -500 ? -1 : 0;
            if (!sign) continue;
            if (previous_sign && sign != previous_sign) ++signed_transitions;
            previous_sign = sign;
        }
    }
    void PollInput() override {}
    std::int16_t Input(unsigned port, unsigned device, unsigned index, unsigned id) override {
        if (port >= buttons.size() || index || device != RETRO_DEVICE_JOYPAD) return 0;
        if (id == RETRO_DEVICE_ID_JOYPAD_MASK) return static_cast<std::int16_t>(buttons[port]);
        return id < 16 && (buttons[port] & (1u << id));
    }
    void Message(const std::string& text) override { std::cerr << text << '\n'; }
};

void Run(Session& session, unsigned frames = 1) {
    while (frames-- > 0) assert(session.Run());
}

void Open(Session& session, const Api& api, const Launch& launch) {
    const bool opened = session.Open(api, launch);
    if (!opened) std::cerr << launch.game_path << ": " << session.Error() << '\n';
    assert(opened);
}

void CheckDisc(const Api& api, const fs::path& base, const std::string& revision, const fs::path& chd = {}) {
    const auto disc = chd.empty() ? WriteSaturnDisc(base / "disc") : chd;
    const Launch launch{disc.string(), "nightshade-system:saturn:test:" + disc.filename().string(),
        "mednafen_saturn", revision, (base / "bios").string(), (base / "owner/saves").string(),
        {{"beetle_saturn_region", "na"}}, (base / "owner/settings").string()};
    if (chd.empty()) CheckInspection(api, launch);
    SaturnHost host;
    Session session(host);
    auto missing_bios = launch;
    missing_bios.save_directory = (base / "missing-bios/saves").string();
    assert(!session.Open(api, missing_bios));
    assert(session.Error().find("mpr-17933.bin") != std::string::npos);
    assert(!fs::exists(missing_bios.save_directory) || fs::is_empty(missing_bios.save_directory));
    const auto bios = WriteSaturnBios(launch.system_directory);
    assert(fs::is_regular_file(bios));

    const auto memory = [&](unsigned kind, std::size_t size) {
        auto* data = static_cast<std::uint8_t*>(api.get_memory_data(kind));
        assert(data && api.get_memory_size(kind) == size);
        return data;
    };
    const auto ram = [&] { return memory(RETRO_MEMORY_SYSTEM_RAM, kSaturnWorkRamSize); };
    const auto work = [&](std::size_t offset) { return SaturnWorkWord(ram(), offset); };
    const auto bram = [&] { return memory(RETRO_MEMORY_SAVE_RAM, kSaturnBramSize); };
    const auto ready = [&] { return work(kSaturnDiscProgress) == 0x1003 && work(kSaturnPad1) == 4 && work(kSaturnPad2) == 4; };
    const auto boot = [&] {
        unsigned frames = 0;
        while (frames < 480 && !ready()) { Run(session); ++frames; }
        Run(session, 3);
        if (!ready() || !Red(host.top) || !Blue(host.bottom)) {
            std::cerr << "Tidal Signal after " << frames << " frames: marker " << std::hex << work(kSaturnMarker)
                      << ", CD progress " << work(kSaturnDiscProgress) << ", pads " << work(kSaturnPad1) << '/'
                      << work(kSaturnPad2) << ", top " << host.top << ", bottom " << host.bottom << std::dec << '\n';
        }
        assert(work(kSaturnMarker) == 0x4e53 && work(kSaturnMarker + 2) == 0x5353);
        assert(ready() && host.frames && Red(host.top) && Blue(host.bottom));
        const std::array<std::uint16_t, 4> expected{0x4100, kSaturnDataFad, 0x0100, kSaturnAudioFad};
        for (unsigned i = 0; i < expected.size(); ++i) assert(work(kSaturnToc + 2 * i) == expected[i]);
        return frames;
    };

    Open(session, api, launch);
    const auto first_boot = boot();
    for (unsigned i = 0; i < 240 && host.signed_transitions < 24; ++i) Run(session);
    if (host.signed_transitions < 24) {
        std::cerr << "Saturn CD-DA: energy " << host.audio_energy << ", waveform transitions " << host.signed_transitions << '\n';
    }
    assert(host.audio_energy > 100000 && host.signed_transitions >= 24);
    const auto fresh = bram()[kSaturnSaveByte];
    assert(fresh != kSaturnSaveValue && work(kSaturnSavedAtBoot) == fresh);
    constexpr auto press_a = static_cast<std::uint16_t>(1u << RETRO_DEVICE_ID_JOYPAD_B);
    host.buttons[1] = press_a;
    Run(session, 5);
    assert(work(kSaturnPad1) == 4 && work(kSaturnPad2) == 0);
    assert(Red(host.top) && Yellow(host.bottom) && bram()[kSaturnSaveByte] == fresh);
    host.buttons = {press_a, 0};
    Run(session, 5);
    assert(work(kSaturnPad1) == 0 && work(kSaturnPad2) == 4);
    assert(Green(host.top) && Blue(host.bottom) && bram()[kSaturnSaveByte] == kSaturnSaveValue);
    host.buttons = {};
    Run(session, 5);
    assert(Red(host.top) && Blue(host.bottom));

    SetSaturnWorkWord(ram(), kSaturnState, 0x3553);
    assert(session.SaveState(0));
    SetSaturnWorkWord(ram(), kSaturnState, 0x5271);
    assert(session.LoadState(0) && work(kSaturnState) == 0x3553);
    const fs::path savefile = session.SaveBase() + ".srm";
    assert(session.Close() && fs::file_size(savefile) == kSaturnBramSize);
    Open(session, api, launch);
    boot();
    assert(work(kSaturnSavedAtBoot) == kSaturnSaveValue && bram()[kSaturnSaveByte] == kSaturnSaveValue);
    assert(session.LoadState(0) && work(kSaturnState) == 0x3553 && session.Close());

    auto other = launch;
    other.save_directory = (base / "other/saves").string();
    other.settings_directory = (base / "other/settings").string();
    Open(session, api, other);
    boot();
    assert(work(kSaturnSavedAtBoot) == fresh && bram()[kSaturnSaveByte] == fresh);
    assert(!session.LoadState(0) && session.Close());
    std::cout << "PASS: Saturn " << (chd.empty() ? "CUE" : "CHD")
              << ", authored BIOS boot, XRGB8888, drive TOC and CD-DA, two pads, state and isolated BRAM ("
              << revision << ", first boot " << first_boot << " frames)\n";
}
} // namespace

int main(int argc, char** argv) {
    if (argc == 3 && std::string_view(argv[1]) == "--write-saturn-fixtures") {
        WriteSaturnDisc(argv[2]);
        return 0;
    }
    assert(argc == 4 || argc == 5);
    auto* library = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
    if (!library) { std::cerr << dlerror() << '\n'; return 1; }
    Api api;
#define BIND(name) api.name = reinterpret_cast<decltype(api.name)>(dlsym(library, "retro_" #name)); assert(api.name)
    BIND(api_version); BIND(init); BIND(deinit); BIND(set_environment); BIND(set_video_refresh);
    BIND(set_audio_sample); BIND(set_audio_sample_batch); BIND(set_input_poll); BIND(set_input_state);
    BIND(get_system_info); BIND(get_system_av_info); BIND(set_controller_port_device);
    BIND(load_game); BIND(unload_game); BIND(run); BIND(reset); BIND(serialize_size);
    BIND(serialize); BIND(unserialize); BIND(get_memory_data); BIND(get_memory_size);
#undef BIND
    const fs::path base(argv[2]);
    CheckDisc(api, base / "cue", argv[3]);
    if (argc == 5) CheckDisc(api, base / "chd", argv[3], argv[4]);
    dlclose(library);
}
