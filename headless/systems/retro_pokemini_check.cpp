// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#include "diagnostic_pokemini.h"
#include "retro_inspect_check.h"
#include "retro_session.h"
#include <algorithm>
#include <cassert>
#include <cstring>
#include <dlfcn.h>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <set>

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"

using namespace Nightshade::Retro;
namespace fs = std::filesystem;

namespace {
struct TestHost final : Host {
    static constexpr unsigned width = 96, height = 64;
    std::vector<std::uint8_t> rgb;
    std::set<unsigned> animation;
    std::uint64_t audio_energy = 0;
    unsigned frames = 0;
    bool a_pressed = false;
    bool power_off_timed_out = false;

    unsigned Red(unsigned x, unsigned y) const { return rgb.at((y * width + x) * 3); }
    void Video(const Frame& frame) override {
        if (!frame.pixels) return;
        assert(frame.width == width && frame.height == height && frame.pitch >= width * 2 &&
            frame.format == RETRO_PIXEL_FORMAT_RGB565);
        const auto* bytes = static_cast<const std::uint8_t*>(frame.pixels);
        rgb.resize(width * height * 3);
        for (unsigned y = 0; y < height; ++y) {
            for (unsigned x = 0; x < width; ++x) {
                std::uint16_t pixel;
                std::memcpy(&pixel, bytes + y * frame.pitch + x * 2, sizeof(pixel));
                const auto at = (y * width + x) * 3;
                rgb[at] = (pixel >> 11) * 255 / 31;
                rgb[at + 1] = ((pixel >> 5) & 63) * 255 / 63;
                rgb[at + 2] = (pixel & 31) * 255 / 31;
            }
        }
        animation.insert(Red(80, 32));
        ++frames;
    }
    void Audio(std::span<const std::int16_t> data, double rate) override {
        assert(data.size() % 2 == 0 && rate > 8'000 && rate < 384'000);
        for (const auto sample : data) audio_energy += std::abs(static_cast<int>(sample));
    }
    void PollInput() override {}
    std::int16_t Input(unsigned port, unsigned device, unsigned index, unsigned id) override {
        if (port || index || device != RETRO_DEVICE_JOYPAD || !a_pressed) return 0;
        return id == RETRO_DEVICE_ID_JOYPAD_MASK ? 1 << RETRO_DEVICE_ID_JOYPAD_A : id == RETRO_DEVICE_ID_JOYPAD_A;
    }
    void Message(const std::string& message) override {
        if (message.find("Failed to power off virtual Pokemon Mini console") != std::string::npos)
            power_off_timed_out = true;
        std::cerr << message << '\n';
    }
    void Capture(const fs::path& path) const {
        assert(!rgb.empty() && stbi_write_png(path.c_str(), width, height, 3, rgb.data(), width * 3));
    }
};

void WriteFixture(const fs::path& path, std::span<const std::uint8_t> bytes) {
    std::ofstream stream(path, std::ios::binary);
    stream.write(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    assert(stream.good());
}

unsigned ReadSaveByte(const fs::path& path, std::size_t offset) {
    std::ifstream stream(path, std::ios::binary);
    stream.seekg(offset);
    const auto value = stream.get();
    assert(value != EOF);
    return value;
}

std::vector<std::uint8_t> ReadFixture(const fs::path& path) {
    std::ifstream stream(path, std::ios::binary);
    assert(stream.good());
    return {std::istreambuf_iterator<char>(stream), {}};
}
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
    api.exit_save_ram = reinterpret_cast<decltype(api.exit_save_ram)>(dlsym(library, "retro_nightshade_exit_save_ram"));
    assert(api.exit_save_ram);

    const fs::path fixtures = argv[2], output = argv[3];
    fs::create_directories(fixtures / "bios");
    fs::create_directories(output);
    const Launch launch{(fixtures / "diagnostic.min").string(), "nightshade-system:pokemini:test:diagnostic.min",
        "pokemini", argv[4], (fixtures / "bios").string(), (fixtures / "saves").string(),
        {{"pokemini_video_scale", "1x"}, {"pokemini_60hz_mode", "disabled"}, {"pokemini_lcdmode", "2shades"},
         {"pokemini_palette", "Monochrome"}}, (fixtures / "config").string()};
    WriteFixture(launch.game_path, Test::DiagnosticPokeMini());
    Test::CheckInspection(api, launch);

    TestHost host;
    {
        Session session(host);
        auto missing_save_api = api;
        missing_save_api.exit_save_ram = nullptr;
        assert(!session.Open(missing_save_api, launch) && !session.Run());
        for (const auto size : {8192u, (2u << 20) + 1}) {
            auto rejected = launch;
            rejected.game_path = (fixtures / "invalid-size.min").string();
            rejected.game_key = "nightshade-system:pokemini:test:invalid-size.min";
            WriteFixture(rejected.game_path, std::vector<std::uint8_t>(size));
            assert(!session.Open(api, rejected) && !session.Run());
        }
        if (!session.Open(api, launch)) { std::cerr << session.Error() << '\n'; return 1; }
        const auto run = [&](unsigned count) { for (unsigned i = 0; i < count; ++i) assert(session.Run()); };
        const auto work_ram = [&] {
            const auto* bytes = static_cast<const std::uint8_t*>(api.get_memory_data(RETRO_MEMORY_SYSTEM_RAM));
            assert(bytes && api.get_memory_size(RETRO_MEMORY_SYSTEM_RAM) > Test::kPokeMiniPowerOffset);
            return bytes;
        };
        const auto frame_count = [&] { return work_ram()[Test::kPokeMiniFrameOffset]; };
        const auto key_down = [&] { return (work_ram()[Test::kPokeMiniKeyOffset] & Test::kPokeMiniKeyA) == 0; };
        const auto marker_seen = [&] {
            return std::equal(Test::kPokeMiniMarker.begin(), Test::kPokeMiniMarker.end(),
                work_ram() + Test::kPokeMiniMarkerOffset);
        };
        const auto battery = [&] {
            auto* bytes = static_cast<std::uint8_t*>(api.get_memory_data(RETRO_MEMORY_SAVE_RAM));
            assert(bytes && api.get_memory_size(RETRO_MEMORY_SAVE_RAM) == 8192);
            return bytes;
        };

        run(16);
        assert(marker_seen() && frame_count() > 0);
        host.animation.clear();
        run(24);
        assert(host.frames >= 24 && host.animation.size() >= 2 && host.audio_energy > 0);
        const auto dark = host.Red(16, 32), light = host.Red(48, 32);
        assert(dark + 100 < light && !key_down());
        host.Capture(output / "Pokemon-Mini-idle.png");
        host.a_pressed = true;
        run(4);
        assert(key_down() && host.Red(48, 32) == dark);
        host.Capture(output / "Pokemon-Mini-button-a.png");
        assert(session.SaveState(0));
        const auto saved_frame = frame_count();
        host.a_pressed = false;
        run(6);
        assert(frame_count() > saved_frame && !key_down() && host.Red(48, 32) == light);
        assert(session.LoadState(0) && frame_count() == saved_frame && key_down());

        constexpr unsigned save_offset = 0x100;
        battery()[save_offset] = 0x35;
        assert(session.SaveRam());
        const fs::path save_path = session.SaveBase() + ".srm";
        const fs::path pending = save_path.string() + ".pending";
        assert(fs::file_size(save_path) == 8192 && ReadSaveByte(save_path, save_offset) == 0x35);
        WriteFixture(pending, std::array<std::uint8_t, 1>{0x4e});
        battery()[save_offset] = 0x69;
        assert(!session.SaveRamForExit());
        assert(ReadSaveByte(save_path, save_offset) == 0x35 && ReadSaveByte(pending, 0) == 0x4e);
        assert(frame_count() == saved_frame && key_down() && work_ram()[Test::kPokeMiniPowerOffset] == 0);
        run(4);
        assert(marker_seen() && frame_count() > saved_frame && battery()[save_offset] == 0x69);
        assert(fs::remove(pending) && session.SaveRamForExit());
        assert(ReadSaveByte(save_path, save_offset) == 0x69 && work_ram()[Test::kPokeMiniPowerOffset] == 0 && session.Close());
        assert(session.Open(api, launch) && battery()[save_offset] == 0x69);
        run(16);
        assert(marker_seen() && session.Close() && !host.power_off_timed_out);

        auto playback = launch;
        playback.save_directory = (fixtures / "playback-profile" / "saves").string();
        playback.settings_directory = (fixtures / "playback-profile" / "config").string();
        playback.save_profile_key = "playback-proof";
        assert(session.InspectOptions(api, playback) && session.HasSystemDefaults() && !session.TimeControlsEnabled());
        assert(session.SaveOption("nightshade_time_controls", "on"));
        assert(session.Open(api, playback) && session.TimeControlsEnabled() && !session.RewindFrame());

        run(40);
        battery()[save_offset] = 0x53;
        run(4);
        const unsigned earlier_frame = frame_count();
        const auto earlier_picture = host.rgb;
        const auto earlier_audio = host.audio_energy;
        assert(!key_down() && host.Red(48, 32) == light && session.SaveRam() && session.SaveState(0));
        const auto playback_save = session.SaveBase() + ".srm";
        const auto playback_state = session.SaveBase() + ".state0";
        assert(ReadSaveByte(playback_save, save_offset) == 0x53);
        const auto saved_state = ReadFixture(playback_state);

        host.a_pressed = true;
        battery()[save_offset] = 0xa6;
        for (unsigned frame = 0; frame < 2; ++frame) assert(session.Run(Playback::fast_forward));
        const unsigned fast_frame = frame_count();
        assert(fast_frame > earlier_frame && host.audio_energy == earlier_audio);
        for (unsigned frame = 0; frame < 2; ++frame) assert(session.Run(Playback::slow_motion));
        assert(frame_count() > fast_frame && key_down() && host.Red(48, 32) == dark &&
               battery()[save_offset] == 0xa6 && host.audio_energy == earlier_audio);
        assert(session.SaveRam());
        const auto newer_save = ReadFixture(playback_save);
        assert(newer_save.at(save_offset) == 0xa6);

        const unsigned displayed = host.frames;
        assert(session.RewindFrame() && host.frames == displayed + 1 && host.rgb == earlier_picture &&
               frame_count() == earlier_frame && !key_down() && battery()[save_offset] == 0x53 &&
               host.audio_energy == earlier_audio);
        assert(ReadFixture(playback_save) == newer_save && ReadFixture(playback_state) == saved_state);

        host.a_pressed = false;
        assert(session.Run() && frame_count() > earlier_frame && host.audio_energy > earlier_audio);
        assert(session.Close() && ReadSaveByte(playback_save, save_offset) == 0x53 &&
               ReadFixture(playback_state) == saved_state);
        assert(session.Open(api, playback) && session.TimeControlsEnabled() && battery()[save_offset] == 0x53);
        assert(session.LoadState(0) && frame_count() == earlier_frame && session.Close());
        const auto reopened_save = ReadFixture(playback_save);
        assert(reopened_save.at(save_offset) == 0x53);

        auto another = playback;
        another.save_directory = (fixtures / "another-profile" / "saves").string();
        another.settings_directory = (fixtures / "another-profile" / "config").string();
        another.save_profile_key = "another-player";
        assert(session.Open(api, another) && !session.TimeControlsEnabled());
        assert(!session.AllowsPlayback(Playback::fast_forward) && !session.RewindFrame());
        assert(battery()[save_offset] == 0xff && !session.LoadState(0) && session.Close());
        assert(ReadSaveByte(save_path, save_offset) == 0x69);
        assert(ReadFixture(playback_save) == reopened_save && ReadFixture(playback_state) == saved_state);
        assert(ReadFixture(launch.game_path) == Test::DiagnosticPokeMini() && !host.power_off_timed_out);
        std::cout << "PASS: Pokemon Mini held playback, LCD and EEPROM rewind, resumed audio, and isolated profile data\n";

        assert(fs::is_empty(fixtures / "bios"));
        for (const auto& entry : fs::recursive_directory_iterator(fixtures))
            assert(entry.path().extension() != ".eep");
    }
    dlclose(library);
    std::cout << "PASS: Pokemon Mini FreeBIOS boot, 96x64 animated LCD, A input, PWM audio, state restoration, "
                 "invalid ROM recovery, protected EEPROM retry and persistence (" << argv[4] << ")\n";
}
