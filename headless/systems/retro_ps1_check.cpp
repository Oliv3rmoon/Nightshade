// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#include "diagnostic_ps1.h"
#include "retro_inspect_check.h"
#include <algorithm>
#include <array>
#include <cassert>
#include <cstring>
#include <dlfcn.h>

using namespace Nightshade::Retro;
using namespace Nightshade::Retro::Test;
namespace fs = std::filesystem;

namespace {
struct Ps1Host final : Host {
    unsigned frames = 0;
    std::uint64_t audio_energy = 0;
    std::int16_t buttons = 0;
    bool red = false, green = false, patterned = false;

    void Video(const Frame& frame) override {
        if (!frame.pixels || frame.width < 200 || frame.height < 160) return;
        assert(frame.width <= 1024 && frame.height <= 640);
        const bool rgba = frame.format == RETRO_PIXEL_FORMAT_XRGB8888;
        const unsigned bytes = rgba ? 4 : 2;
        assert(frame.pitch >= frame.width * bytes);
        for (unsigned y = frame.height / 3; y < frame.height * 3 / 4; y += 5) {
            const auto* line = static_cast<const std::uint8_t*>(frame.pixels) + y * frame.pitch;
            for (unsigned x : {frame.width / 8, frame.width / 2}) {
                std::uint32_t packed = 0;
                std::memcpy(&packed, line + x * bytes, bytes);
                const bool rgb565 = frame.format == RETRO_PIXEL_FORMAT_RGB565;
                const unsigned r = rgba ? (packed >> 16) & 255 : ((packed >> (rgb565 ? 11 : 10)) & 31) * 8;
                const unsigned g = rgba ? (packed >> 8) & 255 : ((packed >> 5) & (rgb565 ? 63 : 31)) * (rgb565 ? 4 : 8);
                const unsigned b = rgba ? packed & 255 : (packed & 31) * 8;
                red |= r > 130 && g < 110 && b < 110;
                green |= g > 130 && r < 120 && b < 120;
                patterned |= r > 150 && g > 135 && b < 115;
            }
        }
        ++frames;
    }
    void Audio(std::span<const std::int16_t> samples, double rate) override {
        assert(samples.size() % 2 == 0 && rate > 8000 && rate < 96000);
        for (const auto sample : samples) audio_energy += std::abs(static_cast<int>(sample));
    }
    void PollInput() override {}
    std::int16_t Input(unsigned port, unsigned device, unsigned index, unsigned id) override {
        if (port || index || device != RETRO_DEVICE_JOYPAD) return 0;
        if (id == RETRO_DEVICE_ID_JOYPAD_MASK) return buttons;
        return id < 16 && (buttons & (1u << id));
    }
    void Message(const std::string& text) override { std::cerr << text << '\n'; }
};

std::uint32_t ReadWord(const std::uint8_t* ram, std::size_t offset) {
    return std::uint32_t{ram[offset]} | (std::uint32_t{ram[offset + 1]} << 8) |
           (std::uint32_t{ram[offset + 2]} << 16) | (std::uint32_t{ram[offset + 3]} << 24);
}

void Run(Session& session, unsigned frames) {
    while (frames-- > 0) assert(session.Run());
}

void Open(Session& session, const Api& api, const Launch& launch) {
    if (!session.Open(api, launch)) {
        std::cerr << "Could not open diagnostic PlayStation media: " << session.Error() << '\n';
        std::abort();
    }
}
} // namespace

int main(int argc, char** argv) {
    if (argc == 3 && std::string_view(argv[1]) == "--write-ps1-fixtures") {
        WritePs1DiagnosticDisc(argv[2]);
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
    const auto media = base / "games";
    const auto cue = WritePs1DiagnosticDisc(media);
    const Launch launch{cue.string(), "nightshade-system:ps1:test:diagnostic.cue", "swanstation", argv[3],
        (base / "bios").string(), (base / "saves").string(),
        {{"swanstation_CPU_ExecutionMode", "Interpreter"}, {"swanstation_GPU_Renderer", "Software"},
         {"swanstation_MemoryCards_Card1Type", "Libretro"}, {"swanstation_MemoryCards_Card2Type", "None"}},
        (base / "config").string()};
    auto metadata = launch;
    metadata.save_directory = (base / "metadata-only/saves").string();
    CheckInspection(api, metadata);

    Ps1Host host;
    {
        Session session(host);
        const auto ram = [&] {
            auto* bytes = static_cast<std::uint8_t*>(api.get_memory_data(RETRO_MEMORY_SYSTEM_RAM));
            assert(bytes && api.get_memory_size(RETRO_MEMORY_SYSTEM_RAM) >= 2 * 1024 * 1024);
            return bytes;
        };
        const auto until_boot = [&](std::uint32_t marker) {
            std::uint32_t actual = 0;
            for (unsigned i = 0; i < 720 && actual != marker; ++i) {
                Run(session, 1);
                actual = ReadWord(ram(), kPs1BootMarker);
            }
            if (actual != marker)
                std::cerr << "Missing PS1 diagnostic boot marker, saw 0x" << std::hex << actual << std::dec << '\n';
            assert(actual == marker);
        };
        const auto card = [&] {
            auto* bytes = static_cast<std::uint8_t*>(api.get_memory_data(RETRO_MEMORY_SAVE_RAM));
            assert(bytes && api.get_memory_size(RETRO_MEMORY_SAVE_RAM) == 128 * 1024);
            return bytes;
        };
        auto invalid = launch;
        invalid.game_path = (media / "invalid.cue").string();
        invalid.save_directory = (base / "invalid/saves").string();
        for (const auto* track : {"absent.bin", "../outside.bin"}) {
            std::ofstream cue_file(invalid.game_path);
            cue_file << "FILE \"" << track << "\" BINARY\n  TRACK 01 MODE2/2352\n    INDEX 01 00:00:00\n";
            cue_file.close();
            assert(!session.Open(api, invalid) && !fs::exists(invalid.save_directory));
        }
        assert(!fs::exists(launch.system_directory));
        Open(session, api, launch);
        until_boot(kPs1DiscBoot); // OpenBIOS reads SYSTEM.CNF and executes the original disc program.
        const auto options = session.Options();
        assert(std::none_of(options.begin(), options.end(), [](const CoreOption& option) {
            return option.key == "swanstation_ControllerPorts_MultitapMode";
        }));
        assert(session.Close());
        assert(!fs::exists(launch.system_directory));

        WritePs1DiagnosticBios(fs::path(launch.system_directory) / "scph5501.bin");
        Open(session, api, launch);
        until_boot(kPs1DiscBoot);
        Run(session, 24);
        assert(host.frames >= 24 && host.red && host.patterned && host.audio_energy > 10000);
        assert(ReadWord(ram(), kPs1PadMarker) == 0x40);

        host.buttons = 1 << RETRO_DEVICE_ID_JOYPAD_B; // physical Cross on SwanStation's standard mapping
        Run(session, 8);
        assert(ReadWord(ram(), kPs1PadMarker) == 0 && host.green);
        host.buttons = 0;
        Run(session, 8);
        assert(ReadWord(ram(), kPs1PadMarker) == 0x40);

        ram()[kPs1StateMarker] = 0x39;
        assert(session.SaveState(0));
        ram()[kPs1StateMarker] = 0x75;
        assert(session.LoadState(0) && ram()[kPs1StateMarker] == 0x39);
        api.reset();
        Run(session, 8);
        until_boot(kPs1DiscBoot);
        assert(ram()[kPs1StateMarker] == 0);

        constexpr std::size_t card_offset = 0x2800;
        constexpr std::array<std::uint8_t, 4> signature{0x28, 0x6c, 0xef, 0x47};
        std::copy(signature.begin(), signature.end(), card() + card_offset);
        const fs::path save_path = session.SaveBase() + ".srm";
        assert(session.Close() && fs::file_size(save_path) == 128 * 1024);
        Open(session, api, launch);
        assert(std::equal(signature.begin(), signature.end(), card() + card_offset));
        until_boot(kPs1DiscBoot);
        assert(session.Close());

        auto alternate_profile = launch;
        alternate_profile.save_directory = (base / "second-profile/saves").string();
        alternate_profile.settings_directory = (base / "second-profile/config").string();
        Open(session, api, alternate_profile);
        assert(!std::equal(signature.begin(), signature.end(), card() + card_offset));
        until_boot(kPs1DiscBoot);
        assert(session.Close());

        if (argc == 5) {
            auto chd = launch;
            chd.game_path = argv[4];
            chd.game_key = "nightshade-system:ps1:test:diagnostic.chd";
            Open(session, api, chd);
            until_boot(kPs1DiscBoot);
            assert(session.Close());
            std::cout << "PASS: original PlayStation diagnostic code runs from a real CHD via authored test firmware\n";
        }
    }
    for (const auto& entry : fs::recursive_directory_iterator(base))
        assert(entry.path().extension() != ".mcd" && entry.path().extension() != ".mcr");
    dlclose(library);
    std::cout << "PASS: PlayStation CUE disc execution with bundled OpenBIOS and authored test firmware, "
                 "software video, SPU audio, Cross input, reset/state restore, and profile-isolated 128 KiB cards (" << argv[3] << ")\n";
}
