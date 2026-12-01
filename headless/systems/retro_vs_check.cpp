// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#include "diagnostic_vs.h"
#include "retro_archive_check.h"
#include "retro_inspect_check.h"
#include <algorithm>
#include <cassert>
#include <cstring>
#include <dlfcn.h>

using namespace Nightshade::Retro;
using namespace Nightshade::Retro::Test;
namespace fs = std::filesystem;

namespace {
struct VsHost final : Host {
    unsigned frames = 0;
    std::uint64_t audio_energy = 0;
    std::int16_t buttons = 0;
    bool patterned = false;

    void Video(const Frame& frame) override {
        if (!frame.pixels) return;
        assert(frame.width == 256 && frame.height >= 224 && frame.height <= 240 &&
               frame.pitch >= frame.width * sizeof(std::uint32_t) && frame.format == RETRO_PIXEL_FORMAT_XRGB8888);
        const auto* line = static_cast<const std::uint8_t*>(frame.pixels) + (frame.height / 2) * frame.pitch;
        std::uint32_t previous = 0;
        unsigned changes = 0;
        for (unsigned x = 64; x < 96; ++x) {
            std::uint32_t color;
            std::memcpy(&color, line + x * sizeof(color), sizeof(color));
            color &= 0xffffff;
            if (x != 64 && color != previous) ++changes;
            previous = color;
        }
        patterned |= changes > 16;
        ++frames;
    }
    void Audio(std::span<const std::int16_t> samples, double rate) override {
        assert(samples.size() % 2 == 0 && rate > 8'000 && rate < 384'000);
        for (const auto sample : samples) audio_energy += std::abs(static_cast<int>(sample));
    }
    void PollInput() override {}
    std::int16_t Input(unsigned port, unsigned device, unsigned index, unsigned id) override {
        if (port || index || device != RETRO_DEVICE_JOYPAD) return 0;
        if (id == RETRO_DEVICE_ID_JOYPAD_MASK) return buttons;
        return id < 16 && (buttons & (1u << id));
    }
};

void WriteFixture(const fs::path& path, std::span<const std::uint8_t> bytes) {
    std::ofstream file(path, std::ios::binary);
    file.write(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    assert(file.good());
}

std::string DipKey(unsigned index) { return "mesen_vs_dip_" + std::to_string(index + 1); }
}

int main(int argc, char** argv) {
    if (argc == 3 && std::string_view(argv[1]) == "--write-archive-fixtures") {
        fs::create_directories(argv[2]);
        WriteFixture(fs::path(argv[2]) / "diagnostic.nes", DiagnosticVS());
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

    const fs::path fixtures(argv[2]);
    fs::create_directories(fixtures / "bios");
    const Launch launch{(fixtures / "diagnostic.nes").string(), "nightshade-system:vs:test:diagnostic.nes",
        "mesen", argv[3], (fixtures / "bios").string(), (fixtures / "saves").string(), {},
        (fixtures / "config").string()};
    const auto cartridge = DiagnosticVS();
    WriteFixture(launch.game_path, cartridge);
    auto metadata = launch;
    metadata.save_directory = (fixtures / "metadata-only/saves").string();
    CheckInspection(api, metadata);

    VsHost host;
    {
        Session session(host);
        assert(session.InspectOptions(api, launch));
        const auto inspected = session.Options();
        for (unsigned index = 0; index < 8; ++index) {
            const auto dip = std::find_if(inspected.begin(), inspected.end(), [&](const auto& option) {
                return option.key == DipKey(index);
            });
            assert(dip != inspected.end() && dip->visible && dip->next_launch == "Auto" && dip->values.size() == 3);
        }
        assert(!fs::exists(launch.save_directory));

        auto invalid = launch;
        invalid.game_path = (fixtures / "truncated.nes").string();
        invalid.game_key = "nightshade-system:vs:test:truncated.nes";
        WriteFixture(invalid.game_path, std::span(cartridge).first(16));
        assert(!session.Open(api, invalid) && !session.Run());
        auto home_console = cartridge;
        home_console[7] = 0x08; // keep the NES 2.0 header, clear its VS. console type
        invalid.game_path = (fixtures / "home-console.nes").string();
        invalid.game_key = "nightshade-system:vs:test:home-console.nes";
        WriteFixture(invalid.game_path, home_console);
        assert(!session.Open(api, invalid) && !session.Run());
        if (!OpenArchive(session, api, launch)) return 1;
        const auto run = [&](unsigned count) { while (count-- > 0) assert(session.Run()); };
        const auto ram = [&] {
            auto* bytes = static_cast<std::uint8_t*>(api.get_memory_data(RETRO_MEMORY_SYSTEM_RAM));
            assert(bytes && api.get_memory_size(RETRO_MEMORY_SYSTEM_RAM) == 2048);
            return bytes;
        };
        const auto check_boot = [&] {
            assert(std::equal(kVsMarker.begin(), kVsMarker.end(), ram() + kVsMarkerOffset));
        };
        const auto coins = [&] { return ram()[kVsPort1] & kVsCoinMask; };
        const auto dips = [&] { return ((ram()[kVsPort1] >> 3) & 3) | (ram()[kVsPort2] & 0xfc); };
        const auto battery = [&] {
            auto* bytes = static_cast<std::uint8_t*>(api.get_memory_data(RETRO_MEMORY_SAVE_RAM));
            assert(bytes && api.get_memory_size(RETRO_MEMORY_SAVE_RAM) == 8192);
            return bytes;
        };

        run(20);
        check_boot();
        assert(coins() == 0 && dips() == 0 && host.frames >= 18 && host.patterned && host.audio_energy > 10000);
        for (const auto& [button, expected] : std::array{
                 std::pair{RETRO_DEVICE_ID_JOYPAD_L2, kVsCoin1}, std::pair{RETRO_DEVICE_ID_JOYPAD_R2, kVsCoin2}}) {
            host.buttons = 1 << button;
            unsigned pressed_frames = 0;
            for (unsigned frame = 0; frame < 10; ++frame) {
                run(1);
                assert((coins() & ~expected) == 0);
                if (coins() == expected) ++pressed_frames;
            }
            assert(pressed_frames == 4 && coins() == 0); // holding a trigger inserts one coin
            host.buttons = 0;
            run(2);
        }
        for (unsigned index = 0; index < 8; ++index) {
            const auto key = DipKey(index);
            assert(session.SetOption(key, "Enabled"));
            run(2);
            assert(dips() == (1 << index) && (ram()[kVsPort1] & 4) == 0);
            assert(session.SetOption(key, "Disabled"));
            run(2);
            assert(dips() == 0);
        }
        assert(session.SetOption(DipKey(0), "Enabled") && session.SaveOption(DipKey(0), "Enabled"));
        assert(session.SetOption(DipKey(7), "Enabled") && session.SaveOption(DipKey(7), "Enabled"));
        run(2);
        assert(dips() == 0x81);

        ram()[kVsStateByte] = 0x39;
        assert(session.SaveState(0));
        ram()[kVsStateByte] = 0x75;
        assert(session.LoadState(0) && ram()[kVsStateByte] == 0x39);
        api.reset();
        run(20);
        check_boot();
        assert(ram()[kVsStateByte] == 0 && dips() == 0x81);

        constexpr std::size_t save_offset = 0x100;
        constexpr std::array<std::uint8_t, 4> signature{0x6a, 0x15, 0x8c, 0xe7};
        std::copy(signature.begin(), signature.end(), battery() + save_offset);
        const fs::path save_path = session.SaveBase() + ".srm";
        assert(session.Close() && fs::file_size(save_path) == 8192);
        assert(session.Open(api, launch));
        assert(std::equal(signature.begin(), signature.end(), battery() + save_offset));
        run(20);
        assert(dips() == 0x81 && coins() == 0 && session.Close());

        auto second_profile = launch;
        second_profile.save_directory = (fixtures / "another-profile/saves").string();
        second_profile.settings_directory = (fixtures / "another-profile/config").string();
        assert(session.Open(api, second_profile));
        assert(!std::equal(signature.begin(), signature.end(), battery() + save_offset));
        run(20);
        assert(dips() == 0 && coins() == 0 && session.Close());
        for (const auto& entry : fs::recursive_directory_iterator(fixtures))
            assert(entry.path().extension() != ".sav");
        assert(fs::is_empty(fixtures / "bios"));

        CheckZip(api, host, launch, "diagnostic.nes", cartridge);
        if (argc == 5) Check7z(api, host, launch, fs::path(argv[4]) / "diagnostic.nes.7z");
    }
    dlclose(library);
    std::cout << "PASS: VS. System NES 2.0 boot, patterned video and pulse audio, two independent four-frame coin inputs, "
                 "eight live DIP switches, saved choices, state restore, reset, and isolated battery saves (" << argv[3] << ")\n";
}
