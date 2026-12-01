// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#include "retro_session.h"
#include "retro_inspect_check.h"
#include "retro_archive_check.h"
#include "diagnostic_nes.h"
#include <cassert>
#include <cstring>
#include <dlfcn.h>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <numeric>
using namespace Nightshade::Retro;
namespace fs = std::filesystem;
struct TestHost : Host {
    unsigned buttons = 0;
    std::uint64_t frames = 0, samples = 0, audio_sum = 0, video_sum = 0;
    std::vector<std::string> messages;
    void Message(const std::string& text) override { messages.push_back(text); }
    void Video(const Frame& frame) override {
        assert(frame.width == 256 && frame.height == 240);
        assert(frame.format == RETRO_PIXEL_FORMAT_XRGB8888);
        const auto* pixels = static_cast<const std::uint8_t*>(frame.pixels);
        video_sum += std::accumulate(pixels, pixels + frame.height * frame.pitch, std::uint64_t{0});
        ++frames;
    }
    void Audio(std::span<const std::int16_t> audio, double rate) override {
        assert(rate >= 8000 && rate <= 384000);
        samples += audio.size() / 2;
        for (auto value : audio) audio_sum += value < 0 ? -static_cast<int>(value) : value;
    }
    void PollInput() override {}
    std::int16_t Input(unsigned port, unsigned device, unsigned, unsigned id) override {
        if (port || device != RETRO_DEVICE_JOYPAD) return 0;
        if (id == RETRO_DEVICE_ID_JOYPAD_MASK) return static_cast<std::int16_t>(buttons);
        return id < 16 && ((buttons >> id) & 1);
    }
};
static void Write(const std::string& path, const std::vector<std::uint8_t>& bytes) {
    std::ofstream file(path, std::ios::binary);
    file.write(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    assert(file.good());
}
static std::vector<std::uint8_t> Read(const std::string& path) {
    std::ifstream file(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}
int main(int argc, char** argv) {
    if (argc == 3 && std::string_view(argv[1]) == "--write-archive-fixtures") {
        const fs::path directory = argv[2];
        fs::create_directories(directory);
        Write((directory / "diagnostic.nes").string(), Test::DiagnosticNES());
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
    Launch launch{(base / "diagnostic.nes").string(), "nightshade-system:nes:test:diagnostic.nes",
        "fceumm", "e0f3086a8104f8fbbe49a2615b10401504a9533f", (base / "bios").string(),
        (base / "saves/player-one").string(), {{"fceumm_overscan", "disabled"},
        {"fceumm_overscan_h_left", "0"}, {"fceumm_overscan_h_right", "0"},
        {"fceumm_overscan_v_top", "0"}, {"fceumm_overscan_v_bottom", "0"}}};
    const auto diagnostic = Test::DiagnosticNES();
    Write(launch.game_path, diagnostic);
    launch.compatibility_report = true;
    std::string battery;
    std::vector<std::uint8_t> stored;
    TestHost host;
    Test::CheckInspection(api, launch);
    {
        Session session(host);
        if (!session.Open(api, launch)) { std::cerr << session.Error() << '\n'; return 1; }
        const auto identity = session.ReportContent();
        self_update_sha256 content_hash;
        self_update_sha256_start(&content_hash);
        self_update_sha256_add(&content_hash, diagnostic.data(), diagnostic.size());
        Nightshade::Compatibility::Digest expected{};
        self_update_sha256_finish(&content_hash, expected.data());
        assert(identity && identity->kind == Nightshade::Compatibility::ContentKind::game_bytes && identity->digest == expected);
        for (unsigned i = 0; i < 120; ++i) assert(session.Run());
        assert(host.frames > 100 && host.samples > 30000 && host.video_sum && host.audio_sum);
        auto* work = static_cast<std::uint8_t*>(api.get_memory_data(RETRO_MEMORY_SYSTEM_RAM));
        auto* ram = static_cast<std::uint8_t*>(api.get_memory_data(RETRO_MEMORY_SAVE_RAM));
        assert(work && ram && work[2] == 0 && ram[1] == 0);
        assert(session.SaveState(0));
        host.buttons = 1u << RETRO_DEVICE_ID_JOYPAD_A;
        for (unsigned i = 0; i < 3; ++i) assert(session.Run());
        assert(work[2] == 1 && ram[1] == 1);
        assert(session.LoadState(0));
        work = static_cast<std::uint8_t*>(api.get_memory_data(RETRO_MEMORY_SYSTEM_RAM));
        assert(work[2] == 0);
        assert(session.SaveRam());
        battery = session.SaveBase() + ".srm";
        stored = Read(battery);
        assert(stored.size() == api.get_memory_size(RETRO_MEMORY_SAVE_RAM));
        Write(battery + ".pending", {5,6});
        assert(!session.SaveRam() && Read(battery) == stored);
        fs::remove(battery + ".pending");
        assert(session.Close() && !session.ReportContent());
    }
    {
        Session session(host);
        assert(session.Open(api, launch));
        assert(std::memcmp(api.get_memory_data(RETRO_MEMORY_SAVE_RAM), stored.data(), stored.size()) == 0);
        assert(session.LoadState(0));
        assert(session.Run());
        assert(session.Close());
    }
    Write(battery, {7,8});
    {
        Session session(host);
        assert(!session.Open(api, launch));
        assert(Read(battery) == std::vector<std::uint8_t>({7,8}));
        launch.save_directory = (base / "saves/player-two").string();
        assert(session.Open(api, launch));
        assert(!session.LoadState(0));
        assert(session.Run() && session.Close());
        assert(Read(battery) == std::vector<std::uint8_t>({7,8}));
    }
    {
        TestHost disk_host;
        auto disk_launch = launch;
        disk_launch.game_path = (base / "diagnostic.fds").string();
        disk_launch.game_key = "nightshade-system:fds:test:diagnostic.fds";
        disk_launch.save_directory = (base / "saves/player-one/fds").string();
        Write(disk_launch.game_path, Test::DiagnosticFDS());
        Session session(disk_host);
        assert(!session.Open(api, disk_launch)); // missing BIOS is a recoverable failure
        Write((base / "bios/disksys.rom").string(), Test::DiagnosticFDSBios());
        if (!session.Open(api, disk_launch)) { std::cerr << session.Error() << '\n'; return 1; }
        const auto pulse = [&](unsigned button) {
            disk_host.buttons = 1u << button; assert(session.Run());
            disk_host.buttons = 0; assert(session.Run());
        };
        for (unsigned i = 0; i < 30; ++i) assert(session.Run());
        auto* work = static_cast<std::uint8_t*>(api.get_memory_data(RETRO_MEMORY_SYSTEM_RAM));
        assert(work && disk_host.video_sum && disk_host.audio_sum);
        const auto initial_status = work[2];
        pulse(RETRO_DEVICE_ID_JOYPAD_R);
        assert((work[2] & 1) != (initial_status & 1)); // actual emulated disk-status register
        if (!(work[2] & 1)) pulse(RETRO_DEVICE_ID_JOYPAD_R); // eject before changing sides
        pulse(RETRO_DEVICE_ID_JOYPAD_L);
        assert(std::any_of(disk_host.messages.begin(), disk_host.messages.end(), [](const auto& s) {
            return s.find("Side B Selected") != s.npos;
        }));
        pulse(RETRO_DEVICE_ID_JOYPAD_R);
        assert(!(work[2] & 1));
        assert(session.SaveState(0));
        pulse(RETRO_DEVICE_ID_JOYPAD_R); assert(work[2] & 1);
        assert(session.LoadState(0));
        assert(session.Run()); work = static_cast<std::uint8_t*>(api.get_memory_data(RETRO_MEMORY_SYSTEM_RAM));
        assert(!(work[2] & 1));
        auto* disk = static_cast<std::uint8_t*>(api.get_memory_data(RETRO_MEMORY_SAVE_RAM));
        assert(disk && api.get_memory_size(RETRO_MEMORY_SAVE_RAM) >= 2*65500);
        disk[128] = 0x7c; // simulate a game's changed disk byte; the source image stays untouched
        assert(session.SaveRam()); const auto saved_disk = Read(session.SaveBase()+".srm");
        assert(session.Close());
        assert(Read(disk_launch.game_path) == Test::DiagnosticFDS());
        assert(session.Open(api, disk_launch));
        assert(std::memcmp(api.get_memory_data(RETRO_MEMORY_SAVE_RAM), saved_disk.data(), saved_disk.size()) == 0);
        assert(session.Run() && session.Close());
        std::cout << "PASS: FDS original diagnostic BIOS, disk insertion/ejection/side change, state restoration, disk-save reload and unchanged source image\n";
    }
    {
        TestHost zip_host;
        Test::CheckZip(api, zip_host, launch, "diagnostic.nes", Test::DiagnosticNES());
        if (argc == 4) Test::Check7z(api, zip_host, launch, fs::path(argv[3]) / "diagnostic.nes.7z");
    }
    dlclose(library);
    std::cout << "PASS: FCEUmm NES CPU/video/audio/input, state restore, battery reload, failed-save preservation, profile isolation and repeat launch\n";
}
