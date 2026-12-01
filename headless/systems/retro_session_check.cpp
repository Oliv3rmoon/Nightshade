// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
// Real-core integration test. The diagnostic cartridge below is original machine code;
// no commercial game or firmware is used.
#include "retro_session.h"
#include "retro_inspect_check.h"
#include "retro_archive_check.h"
#include "diagnostic_rom.h"
#include <cassert>
#include <cstring>
#include <dlfcn.h>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <numeric>

namespace fs = std::filesystem;
using namespace Nightshade::Retro;
struct TestHost : Host {
    unsigned width = 160, height = 144;
    std::size_t frames = 0, samples = 0, polls = 0;
    unsigned buttons = 0;
    unsigned sgb_colors = 0;
    std::uint64_t video_sum = 0, last_frame_sum = 0, audio_sum = 0;
    std::vector<std::string> messages;
    void Video(const Frame& frame) override {
        assert(frame.width == width && frame.height == height);
        assert(frame.format == RETRO_PIXEL_FORMAT_RGB565 || frame.format == RETRO_PIXEL_FORMAT_XRGB8888);
        ++frames;
        const auto* data = static_cast<const unsigned char*>(frame.pixels);
        const auto row_bytes = frame.width * (frame.format == RETRO_PIXEL_FORMAT_XRGB8888 ? 4u : 2u);
        last_frame_sum = 0;
        for (unsigned y = 0; y < frame.height; ++y) {
            const auto* row = data + y * frame.pitch;
            last_frame_sum = std::accumulate(row, row + row_bytes, last_frame_sum);
        }
        video_sum += last_frame_sum;
        if (width == 256) {
            // Sample the Game Boy image inside the SGB border for two PAL01 colors.
            for (unsigned x = 48; x < 56; ++x) {
                const auto* p = data + 40 * frame.pitch;
                if (frame.format == RETRO_PIXEL_FORMAT_RGB565) {
                    std::uint16_t color;
                    std::memcpy(&color, p + x * sizeof(color), sizeof(color));
                    if (color == 0xf800) sgb_colors |= 1;
                    if (color == 0x07c0 || color == 0x07e0) sgb_colors |= 2;
                } else {
                    std::uint32_t color;
                    std::memcpy(&color, p + x * sizeof(color), sizeof(color));
                    color &= 0xf8f8f8;
                    if (color == 0xf80000) sgb_colors |= 1;
                    if (color == 0x00f800) sgb_colors |= 2;
                }
            }
        }
    }
    void Audio(std::span<const std::int16_t> audio, double rate) override {
        assert(rate >= 8000 && rate <= 384000 && audio.size() % 2 == 0);
        samples += audio.size() / 2;
        for (auto value : audio) audio_sum += value < 0 ? -static_cast<int>(value) : value;
    }
    void PollInput() override { ++polls; }
    std::int16_t Input(unsigned port, unsigned device, unsigned, unsigned id) override {
        if (port || device != RETRO_DEVICE_JOYPAD) return 0;
        if (id == RETRO_DEVICE_ID_JOYPAD_MASK) return static_cast<std::int16_t>(buttons);
        return id < 16 && ((buttons >> id) & 1);
    }
    void Message(const std::string& message) override { messages.push_back(message); }
};
static void Write(const fs::path& path, const std::vector<std::uint8_t>& bytes) {
    std::ofstream file(path, std::ios::binary);
    file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    assert(file.good());
}
static std::vector<std::uint8_t> Read(const std::string& path) {
    std::ifstream file(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}
static void CheckPlayback(const Api& api, const fs::path& base, Launch launch, bool advance = false) {
    const auto key = Nightshade::Systems::ParseKey(launch.game_key);
    assert(key);
    const std::string system(Nightshade::Systems::Describe(key->system).id);
    const auto profile = base / "playback" / system;
    launch.settings_directory = (profile / "config").string();
    launch.save_directory = (profile / "saves").string();
    launch.save_profile_key = "playback-proof";
    TestHost host;
    const unsigned input_index = advance ? 0 : 1;
    if (advance) { host.width = 240; host.height = 160; }
    Session session(host);
    constexpr char setting[] = "nightshade_time_controls";
    assert(session.InspectOptions(api, launch) && !session.TimeControlsEnabled());
    assert(session.SaveOption(setting, "on"));
    assert(session.Open(api, launch) && session.TimeControlsEnabled());
    assert(!session.RewindFrame());
    for (unsigned frame = 0; frame < 40; ++frame) assert(session.Run());
    const auto read_input = [&] {
        const auto* work = static_cast<const std::uint8_t*>(api.get_memory_data(RETRO_MEMORY_SYSTEM_RAM));
        return work[input_index] & 1;
    };
    assert(read_input() && session.SaveRam());
    const auto battery_path = session.SaveBase() + ".srm";
    const auto durable_battery = Read(battery_path);
    const auto original_picture = host.last_frame_sum;
    const auto original_samples = host.samples;
    assert(original_picture && original_samples && !durable_battery.empty());

    host.buttons = 1u << RETRO_DEVICE_ID_JOYPAD_A;
    for (unsigned frame = 0; frame < 2; ++frame) assert(session.Run(Playback::fast_forward));
    for (unsigned frame = 0; frame < 2; ++frame) assert(session.Run(Playback::slow_motion));
    assert(!read_input() && host.samples == original_samples);
    const auto battery_size = api.get_memory_size(RETRO_MEMORY_SAVE_RAM);
    const auto* battery = static_cast<const std::uint8_t*>(api.get_memory_data(RETRO_MEMORY_SAVE_RAM));
    assert(battery && battery_size == durable_battery.size());
    const std::vector<std::uint8_t> current_battery(battery, battery + battery_size);
    assert(current_battery != durable_battery);

    const auto displayed = host.frames;
    assert(session.RewindFrame() && read_input() && host.frames == displayed + 1 && host.last_frame_sum == original_picture);
    assert(Read(battery_path) == durable_battery && host.samples == original_samples);
    // mGBA's state loader preserves cartridge battery memory, including when rewinding.
    assert(api.get_memory_size(RETRO_MEMORY_SAVE_RAM) == current_battery.size());
    assert(std::memcmp(api.get_memory_data(RETRO_MEMORY_SAVE_RAM), current_battery.data(), current_battery.size()) == 0);
    host.buttons = 0;
    assert(session.Run() && host.samples > original_samples && read_input());
    battery = static_cast<const std::uint8_t*>(api.get_memory_data(RETRO_MEMORY_SAVE_RAM));
    const std::vector<std::uint8_t> resumed_battery(battery, battery + battery_size);
    assert(session.Close() && Read(battery_path) == resumed_battery);
    assert(session.Open(api, launch));
    assert(std::memcmp(api.get_memory_data(RETRO_MEMORY_SAVE_RAM), resumed_battery.data(), resumed_battery.size()) == 0);
    assert(session.Close());
    std::cout << "PASS: " << system << " opt-in playback, picture and CPU rewind, cartridge battery policy and audio resume\n";
}
static void CheckSuperGameBoy(const Api& api, const fs::path& base, Launch launch) {
    launch.game_path = (base / "sgb.gb").string();
    launch.game_key = "nightshade-system:sgb:test:sgb.gb";
    launch.save_directory = (base / "saves/player-one/sgb").string();
    launch.settings_directory = (base / "config/player-one/sgb").string();
    launch.system_directory = (base / "firmware-not-supplied").string();
    launch.options = {{"mgba_gb_model", "Super Game Boy"}, {"mgba_sgb_borders", "ON"}};
    Write(launch.game_path, Test::DiagnosticSGB());

    TestHost host;
    host.width = 256;
    host.height = 224;
    Session session(host);
    assert(session.Open(api, launch));
    for (int frame = 0; frame < 20; ++frame) assert(session.Run());
    assert(session.AV().geometry.base_width == 256 && session.AV().geometry.base_height == 224);
    assert(host.frames && host.audio_sum && host.sgb_colors == 3);
    auto* work = static_cast<std::uint8_t*>(api.get_memory_data(RETRO_MEMORY_SYSTEM_RAM));
    assert(work && (work[1] & 1));
    assert(session.SaveState(0));
    host.buttons = 1u << RETRO_DEVICE_ID_JOYPAD_A;
    for (int frame = 0; frame < 3; ++frame) assert(session.Run());
    assert((work[1] & 1) == 0);
    assert(session.LoadState(0));
    work = static_cast<std::uint8_t*>(api.get_memory_data(RETRO_MEMORY_SYSTEM_RAM));
    assert(work && (work[1] & 1));
    assert(session.SaveOption("mgba_sgb_borders", "OFF"));
    assert(session.SaveRam());
    const auto first_battery = session.SaveBase() + ".srm";
    const auto saved = Read(first_battery);
    assert(saved.size() == 8192 && session.Close());

    host.width = 160;
    host.height = 144;
    assert(session.Open(api, launch));
    assert(std::memcmp(api.get_memory_data(RETRO_MEMORY_SAVE_RAM), saved.data(), saved.size()) == 0);
    for (int frame = 0; frame < 3; ++frame) assert(session.Run());
    assert(session.AV().geometry.base_width == 160 && session.AV().geometry.base_height == 144);
    assert(session.Close());
    const auto first_saved = Read(first_battery);

    launch.save_directory = (base / "saves/player-two/sgb").string();
    launch.settings_directory = (base / "config/player-two/sgb").string();
    host.width = 256;
    host.height = 224;
    assert(session.Open(api, launch));
    assert(session.SaveBase() + ".srm" != first_battery && !fs::exists(session.SaveBase() + ".state0"));
    for (int frame = 0; frame < 3; ++frame) assert(session.Run());
    assert(session.Close() && Read(first_battery) == first_saved);
    assert(!fs::exists(launch.system_directory));
    std::cout << "PASS: Super Game Boy palette, border toggle, audio and input, state, battery reload, and profile isolation\n";
}
int main(int argc, char** argv) {
    if (argc == 3 && std::string_view(argv[1]) == "--write-archive-fixtures") {
        const fs::path directory = argv[2];
        fs::create_directories(directory);
        Write((directory / "diagnostic.gb"), Test::DiagnosticGB());
        Write((directory / "diagnostic.cgb"), Test::DiagnosticGB(true));
        Write((directory / "diagnostic.gba"), Test::DiagnosticGBA());
        return 0;
    }
    assert(argc == 3 || argc == 4);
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
    const fs::path base = argv[2];
    fs::create_directories(base / "bios");
    Write(base / "diagnostic.gb", Test::DiagnosticGB());
    TestHost host;
    Launch launch;
    launch.game_path = (base / "diagnostic.gb").string();
    launch.game_key = "nightshade-system:gb:usb:diagnostic.gb";
    launch.core_id = "mgba";
    launch.core_revision = "7a12d6d4b9acb14c0ae62c9166b6a2f3d08007f6";
    launch.system_directory = (base / "bios").string();
    launch.save_directory = (base / "saves/player-one/gb").string();
    launch.options = {{"mgba_gb_model", "Game Boy"}, {"mgba_use_bios", "OFF"}};
    Test::CheckInspection(api, launch);
    std::string battery;
    std::vector<std::uint8_t> saved_ram;
    {
        Session session(host);
        if (!session.Open(api, launch)) { std::cerr << session.Error() << '\n'; return 1; }
        {
            Session second(host);
            assert(!second.Open(api, launch)); // single callback owner
        }
        assert(!session.SetOption("not-a-core-option", "anything"));
        for (int frame = 0; frame < 120; ++frame) assert(session.Run());
        assert(host.frames >= 110 && host.samples > 30000 && host.polls > 0);
        assert(host.video_sum && host.audio_sum);
        auto* ram = static_cast<std::uint8_t*>(api.get_memory_data(RETRO_MEMORY_SAVE_RAM));
        auto* work = static_cast<std::uint8_t*>(api.get_memory_data(RETRO_MEMORY_SYSTEM_RAM));
        assert(ram && (ram[1] & 1) == 1);
        assert(work && (work[1] & 1) == 1);
        assert(session.SaveState(0));
        const auto saved_input = work[1];
        host.buttons = 1u << RETRO_DEVICE_ID_JOYPAD_A;
        for (int frame = 0; frame < 5; ++frame) assert(session.Run());
        assert((ram[1] & 1) == 0); // actual CPU program saw the host's A button
        assert((work[1] & 1) == 0);
        assert(session.LoadState(0));
        ram = static_cast<std::uint8_t*>(api.get_memory_data(RETRO_MEMORY_SAVE_RAM));
        work = static_cast<std::uint8_t*>(api.get_memory_data(RETRO_MEMORY_SYSTEM_RAM));
        // mGBA restores the running machine's RAM while intentionally keeping battery
        // storage separate. Check the emulated work RAM, not the raw battery pointer.
        assert(work[1] == saved_input);
        host.buttons = 0;

        const auto state_path = session.SaveBase() + ".state0";
        const auto good_state = Read(state_path);
        auto damaged = good_state;
        damaged.back() ^= 1;
        Write(state_path, damaged);
        const auto before = work[1];
        assert(!session.LoadState(0) && work[1] == before);
        assert(session.Run()); // a rejected state must not end the running game
        Write(state_path, good_state);
        assert(session.LoadState(0));
        assert(!session.SaveState(10));

        assert(session.SaveRam());
        battery = session.SaveBase() + ".srm";
        saved_ram = Read(battery);
        assert(saved_ram.size() == api.get_memory_size(RETRO_MEMORY_SAVE_RAM));
        Write(battery + ".pending", {1,2,3});
        assert(!session.SaveRam() && Read(battery) == saved_ram);
        assert(Read(battery + ".pending") == std::vector<std::uint8_t>({1,2,3}));
        fs::remove(battery + ".pending");
        assert(session.Close());
    }
    // The same save is restored before the next CPU instruction; repeat launch is independent.
    {
        Session session(host);
        assert(session.Open(api, launch));
        auto* ram = static_cast<std::uint8_t*>(api.get_memory_data(RETRO_MEMORY_SAVE_RAM));
        assert(std::memcmp(ram, saved_ram.data(), saved_ram.size()) == 0);
        assert(session.Close());
    }
    // Another core revision must not accept this version's state, but still runs normally.
    {
        Session session(host);
        auto another = launch; another.core_revision = "another-build";
        assert(session.Open(api, another));
        assert(!session.LoadState(0));
        assert(session.Run());
        assert(session.Close());
    }
    // A truncated existing save is never replaced by a new empty game session.
    Write(battery, {7,8});
    {
        Session session(host);
        assert(!session.Open(api, launch));
        assert(Read(battery) == std::vector<std::uint8_t>({7,8}));
    }
    // Another profile starts with a separate save folder, without touching the first.
    {
        Session session(host);
        launch.save_directory = (base / "saves/player-two/gb").string();
        assert(session.Open(api, launch));
        assert(session.SaveBase() + ".srm" != battery);
        assert(session.Close());
        assert(Read(battery) == std::vector<std::uint8_t>({7,8}));
    }
    CheckPlayback(api, base, launch);
    // Exercise both other advertised mGBA machines with original diagnostics too.
    for (const bool advance : {false, true}) {
        TestHost machine;
        if (advance) { machine.width = 240; machine.height = 160; }
        auto other = launch;
        const std::string system = advance ? "gba" : "gbc";
        other.game_path = (base / ("diagnostic." + system)).string();
        other.game_key = "nightshade-system:" + system + ":test:diagnostic." + system;
        other.save_directory = (base / "saves" / system).string();
        other.options["mgba_gb_model"] = advance ? "Game Boy Advance" : "Game Boy Color";
        Write(other.game_path, advance ? Test::DiagnosticGBA() : Test::DiagnosticGB(true));
        Session session(machine);
        assert(session.Open(api, other));
        for (int frame = 0; frame < 90; ++frame) assert(session.Run());
        assert(machine.frames > 60 && machine.video_sum && machine.audio_sum);
        const auto memory_index = advance ? 0 : 1;
        auto* work = static_cast<std::uint8_t*>(api.get_memory_data(RETRO_MEMORY_SYSTEM_RAM));
        assert(work && (work[memory_index] & 1));
        assert(session.SaveState(0));
        machine.buttons = 1u << RETRO_DEVICE_ID_JOYPAD_A;
        for (int frame = 0; frame < 3; ++frame) assert(session.Run());
        assert((work[memory_index] & 1) == 0);
        assert(session.LoadState(0));
        work = static_cast<std::uint8_t*>(api.get_memory_data(RETRO_MEMORY_SYSTEM_RAM));
        assert(work[memory_index] & 1);
        assert(session.SaveRam());
        const auto stored = Read(session.SaveBase() + ".srm");
        assert(stored.size() > 1);
        assert(session.Close());
        assert(session.Open(api, other));
        assert(std::memcmp(api.get_memory_data(RETRO_MEMORY_SAVE_RAM), stored.data(), stored.size()) == 0);
        assert(session.Close());
        std::cout << "PASS: " << system << " real video/audio/controller/state/battery reload\n";
        CheckPlayback(api, base, other, advance);
    }
    {
        TestHost zip_host;
        Test::CheckZip(api, zip_host, launch, "diagnostic.gb", Test::DiagnosticGB());
        if (argc == 4) Test::Check7z(api, zip_host, launch, fs::path(argv[3]) / "diagnostic.gb.7z");
        auto color = launch;
        color.game_key = "nightshade-system:gbc:test:diagnostic.cgb";
        color.options = {{"mgba_gb_model", "Game Boy Color"}, {"mgba_use_bios", "OFF"}};
        Test::CheckZip(api, zip_host, color, "diagnostic.cgb", Test::DiagnosticGB(true));
        if (argc == 4) Test::Check7z(api, zip_host, color, fs::path(argv[3]) / "diagnostic.cgb.7z");
        auto advance = launch;
        advance.game_key = "nightshade-system:gba:test:diagnostic.gba";
        advance.options = {{"mgba_use_bios", "OFF"}};
        zip_host.width = 240; zip_host.height = 160;
        Test::CheckZip(api, zip_host, advance, "diagnostic.gba", Test::DiagnosticGBA());
        if (argc == 4) Test::Check7z(api, zip_host, advance, fs::path(argv[3]) / "diagnostic.gba.7z");
    }
    CheckSuperGameBoy(api, base, launch);
    dlclose(library);
    std::cout << "PASS: actual mGBA GB/GBC/GBA diagnostics, video/audio/input, battery saves, states, checksum rejection, revision mismatch, repeat launch, exclusive session, profile isolation\n";
    std::cout << "frames=" << host.frames << " audio_frames=" << host.samples << " input_polls=" << host.polls << '\n';
}
