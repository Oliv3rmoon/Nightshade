// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#include "diagnostic_vb.h"
#include "retro_inspect_check.h"
#include "retro_session.h"
#include <array>
#include <cassert>
#include <cstring>
#include <dlfcn.h>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <set>

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"

using namespace Nightshade::Retro;
namespace fs = std::filesystem;

namespace {
struct TestHost final : Host {
    std::vector<std::uint8_t> rgb;
    std::array<unsigned, 4> shade{};
    std::set<unsigned> pulse;
    std::array<std::uint64_t, 2> audio_energy{};
    unsigned frames = 0;
    unsigned buttons = 0;

    static constexpr unsigned width = 384, height = 224;

    static std::array<std::uint8_t, 3> RGB(const std::uint8_t* pixel, retro_pixel_format format) {
        if (format == RETRO_PIXEL_FORMAT_XRGB8888) {
            std::uint32_t value;
            std::memcpy(&value, pixel, sizeof(value));
            return {static_cast<std::uint8_t>(value >> 16), static_cast<std::uint8_t>(value >> 8),
                    static_cast<std::uint8_t>(value)};
        }
        assert(format == RETRO_PIXEL_FORMAT_0RGB1555 || format == RETRO_PIXEL_FORMAT_RGB565);
        std::uint16_t value;
        std::memcpy(&value, pixel, sizeof(value));
        const bool rgb565 = format == RETRO_PIXEL_FORMAT_RGB565;
        return {static_cast<std::uint8_t>(((value >> (rgb565 ? 11 : 10)) & 31) * 255 / 31),
                static_cast<std::uint8_t>(((value >> 5) & (rgb565 ? 63 : 31)) * 255 / (rgb565 ? 63 : 31)),
                static_cast<std::uint8_t>((value & 31) * 255 / 31)};
    }

    void Video(const Frame& frame) override {
        assert(frame.pixels && frame.width == width && frame.height == height);
        const unsigned bytes = frame.format == RETRO_PIXEL_FORMAT_XRGB8888 ? 4 : 2;
        assert(frame.pitch >= width * bytes);
        const auto* pixels = static_cast<const std::uint8_t*>(frame.pixels);
        rgb.resize(width * height * 3);
        for (unsigned y = 0; y < height; ++y) {
            for (unsigned x = 0; x < width; ++x) {
                const auto color = RGB(pixels + y * frame.pitch + x * bytes, frame.format);
                std::copy(color.begin(), color.end(), rgb.begin() + (y * width + x) * 3);
            }
        }
        for (unsigned band = 0; band < shade.size(); ++band)
            shade[band] = rgb[(height / 2 * width + band * 96 + 48) * 3];
        pulse.insert(shade[2]);
        ++frames;
    }

    void Audio(std::span<const std::int16_t> data, double rate) override {
        assert(data.size() % 2 == 0 && rate > 8'000 && rate < 384'000);
        for (std::size_t i = 0; i < data.size(); ++i)
            audio_energy[i % 2] += std::abs(static_cast<int>(data[i]));
    }
    void PollInput() override {}
    std::int16_t Input(unsigned port, unsigned device, unsigned index, unsigned id) override {
        if (port || index || device != RETRO_DEVICE_JOYPAD) return 0;
        return id == RETRO_DEVICE_ID_JOYPAD_MASK ? static_cast<std::int16_t>(buttons) :
            id < 16 && ((buttons >> id) & 1);
    }
    void Message(const std::string& message) override { std::cerr << message; }

    void Capture(const fs::path& path) const {
        assert(!rgb.empty() && stbi_write_png(path.c_str(), width, height, 3, rgb.data(), width * 3));
    }
};
}

int main(int argc, char** argv) {
    assert(argc == 5);
    void* library = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
    if (!library) { std::cerr << dlerror() << '\n'; return 1; }
    Api api;
#define BIND(name) api.name = reinterpret_cast<decltype(api.name)>(dlsym(library, "retro_" #name)); assert(api.name)
    BIND(api_version); BIND(init); BIND(deinit); BIND(set_environment); BIND(set_video_refresh);
    BIND(set_audio_sample); BIND(set_audio_sample_batch); BIND(set_input_poll); BIND(set_input_state);
    BIND(get_system_info); BIND(get_system_av_info); BIND(set_controller_port_device);
    BIND(load_game); BIND(unload_game); BIND(run); BIND(reset); BIND(serialize_size);
    BIND(serialize); BIND(unserialize); BIND(get_memory_data); BIND(get_memory_size);
#undef BIND

    const fs::path fixtures = argv[2], output = argv[3];
    fs::create_directories(fixtures);
    fs::create_directories(output);
    const Launch launch{(fixtures / "diagnostic.vb").string(), "nightshade-system:virtualboy:test:diagnostic.vb",
        "mednafen_vb", argv[4], (fixtures / "bios").string(), (fixtures / "saves").string(),
        {{"vb_3dmode", "anaglyph"}, {"vb_anaglyph_preset", "disabled"}, {"vb_color_mode", "black & red"}},
        (fixtures / "config").string()};
    const auto rom = Test::DiagnosticVB();
    {
        std::ofstream file(launch.game_path, std::ios::binary);
        file.write(reinterpret_cast<const char*>(rom.data()), rom.size());
        assert(file.good());
    }
    Test::CheckInspection(api, launch);
    TestHost host;
    {
        Session session(host);
        if (!session.Open(api, launch)) { std::cerr << session.Error() << '\n'; return 1; }
        const auto run = [&](unsigned count) { for (unsigned i = 0; i < count; ++i) assert(session.Run()); };
        const auto ram = [&](unsigned offset) {
            const auto* bytes = static_cast<const std::uint8_t*>(api.get_memory_data(RETRO_MEMORY_SYSTEM_RAM));
            assert(bytes && offset + 4 <= api.get_memory_size(RETRO_MEMORY_SYSTEM_RAM));
            return static_cast<std::uint32_t>(bytes[offset]) | (std::uint32_t{bytes[offset + 1]} << 8) |
                (std::uint32_t{bytes[offset + 2]} << 16) | (std::uint32_t{bytes[offset + 3]} << 24);
        };
        run(4);
        assert(ram(0) == 0x4e515642 && ram(4) > 0);
        host.pulse.clear();
        run(24);
        assert(host.frames >= 24 && host.pulse.size() >= 2);
        assert(host.shade[0] > 0 && host.shade[0] < host.shade[1] &&
               host.shade[1] < host.shade[2] && host.shade[3] == 0);
        assert(host.audio_energy[0] > 0 && host.audio_energy[1] > 0);
        const auto idle = host.shade;
        assert((ram(8) & 0x84) == 0);
        host.Capture(output / "VB-idle.png");

        host.buttons = 1u << RETRO_DEVICE_ID_JOYPAD_A;
        run(4);
        assert((ram(8) & 0x84) == 0x04 && host.shade[1] > idle[1] && host.shade[0] == idle[0]);
        host.Capture(output / "VB-button-a.png");
        host.buttons = 1u << RETRO_DEVICE_ID_JOYPAD_R3;
        run(4);
        assert((ram(8) & 0x84) == 0x80 && host.shade[0] > idle[0] && host.shade[1] == idle[1]);
        host.Capture(output / "VB-right-pad.png");

        assert(session.SaveState(0));
        const auto saved_frame = ram(4);
        run(4);
        assert(ram(4) > saved_frame && session.LoadState(0) && ram(4) == saved_frame);
        auto* save = static_cast<std::uint8_t*>(api.get_memory_data(RETRO_MEMORY_SAVE_RAM));
        assert(save && api.get_memory_size(RETRO_MEMORY_SAVE_RAM) >= 8);
        save[7] = 0x5a;
        assert(session.Close() && session.Open(api, launch));
        save = static_cast<std::uint8_t*>(api.get_memory_data(RETRO_MEMORY_SAVE_RAM));
        assert(save && save[7] == 0x5a);
        run(4);
        assert(ram(0) == 0x4e515642 && session.Close());
    }
    dlclose(library);
    std::cout << "PASS: Virtual Boy original V810 cartridge, 384x224 video and animated brightness, "
                 "stereo audio, A and right directional pad, state restoration, save RAM and repeat session ("
              << argv[4] << ")\n";
}
