// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#include "diagnostic_gw.h"
#include "retro_archive_check.h"
#include "retro_inspect_check.h"
#include <cstring>
#include <dlfcn.h>
#include <fstream>

using namespace Nightshade::Retro;
using namespace Nightshade::Retro::Test;
namespace fs = std::filesystem;

namespace {
struct GwHost final : Host {
    std::array<std::uint16_t, 2> buttons{};
    unsigned frames = 0;
    std::uint64_t audio_energy = 0;
    std::array<std::uint16_t, 3> markers{};
    bool pointer_pressed = false;
    std::int16_t pointer_x = 0;

    void Video(const Frame& frame) override {
        assert(frame.pixels && frame.width == kGwWidth && frame.height == kGwHeight);
        assert(frame.format == RETRO_PIXEL_FORMAT_RGB565 && frame.pitch >= frame.width * 2);
        const auto* line = static_cast<const std::uint8_t*>(frame.pixels) + kGwLockY * frame.pitch;
        constexpr std::array positions{kGwLeftX, kGwCenterX, kGwRightX};
        for (unsigned i = 0; i < positions.size(); ++i) std::memcpy(&markers[i], line + positions[i] * 2, 2);
        ++frames;
    }
    void Audio(std::span<const std::int16_t> samples, double rate) override {
        assert(rate == 44100.0 && samples.size() % 2 == 0);
        for (const auto sample : samples) audio_energy += std::abs(static_cast<int>(sample));
    }
    void PollInput() override {}
    std::int16_t Input(unsigned port, unsigned device, unsigned index, unsigned id) override {
        if (index) return 0;
        if (port == 2 && device == RETRO_DEVICE_POINTER) {
            if (id == RETRO_DEVICE_ID_POINTER_X) return pointer_x;
            if (id == RETRO_DEVICE_ID_POINTER_PRESSED) return pointer_pressed;
            return 0;
        }
        if (port >= buttons.size() || device != RETRO_DEVICE_JOYPAD) return 0;
        if (id == RETRO_DEVICE_ID_JOYPAD_MASK) return static_cast<std::int16_t>(buttons[port]);
        return id < 16 && (buttons[port] & (1u << id));
    }
    void Message(const std::string& text) override { std::cerr << text << '\n'; }
};

void Run(Session& session, unsigned count = 1) {
    while (count-- > 0) assert(session.Run());
}

void Open(Session& session, const Api& api, const Launch& launch) {
    const bool opened = session.Open(api, launch);
    if (!opened) std::cerr << launch.game_path << ": " << session.Error() << '\n';
    assert(opened);
}

void CheckPacked(const Api& api, const Launch& source, const fs::path& archive) {
    GwHost host;
    Session session(host);
    const auto launch = ArchiveLaunch(source, archive);
    Open(session, api, launch);
    Run(session, 2);
    assert(host.frames == 2 && host.markers[1] == GwFixture::kWarm && session.Close());
    assert(!fs::exists(archive.parent_path() / "cartridges") && !fs::exists(archive.parent_path() / kGwFixtureName));
    std::cout << "PASS: " << archive.filename().string() << " original gameplay with no disk extraction\n";
}
} // namespace

int main(int argc, char** argv) {
    if (argc == 3 && std::string_view(argv[1]) == "--write-archive-fixtures") {
        WriteGwFixture(fs::path(argv[2]) / kGwFixtureName);
        return 0;
    }
    assert(argc >= 4 && argc <= 6);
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

    const fs::path base(argv[2]), cartridge = base / "games" / kGwFixtureName;
    WriteGwFixture(cartridge);
    const Launch launch{cartridge.string(), "nightshade-system:gamewatch:test:" + std::string(kGwFixtureName),
        "gw", argv[3], (base / "bios").string(), (base / "owner/saves").string(), {}, (base / "owner/settings").string()};
    CheckInspection(api, launch);
    {
        GwHost host;
        Session session(host);
        const auto warm = GwFixture::kWarm, locked = GwFixture::kLocked;
        auto unreadable = launch;
        unreadable.game_path = (base / "games/not-a-package.mgw").string();
        unreadable.game_key = "nightshade-system:gamewatch:test:not-a-package.mgw";
        unreadable.save_directory = (base / "invalid/saves").string();
        std::ofstream(unreadable.game_path) << "A text file without a simulator package.\n";
        assert(!session.Open(api, unreadable) && session.Error().find("Invalid ROM") != std::string::npos);
        assert(!fs::exists(unreadable.save_directory) || fs::is_empty(unreadable.save_directory));
        Open(session, api, launch);
        Run(session);
        assert(host.frames == 1 && host.markers[1] == warm && host.audio_energy == 0);
        assert(api.serialize_size() == 0 && !session.SaveState(0));
        assert(!fs::exists(session.SaveBase() + ".state0"));
        host.buttons[0] = 1u << RETRO_DEVICE_ID_JOYPAD_LEFT;
        Run(session);
        assert(host.markers[0] == warm && host.markers[1] != warm);
        host.buttons[0] = 0;
        host.buttons[1] = 1u << RETRO_DEVICE_ID_JOYPAD_RIGHT;
        Run(session);
        assert(host.markers[2] == warm && host.markers[0] != warm);
        host.buttons[1] = 0;
        host.pointer_pressed = true;
        Run(session);
        assert(host.markers[1] == warm && host.markers[2] != warm);
        host.pointer_pressed = false;
        host.buttons[0] = 1u << RETRO_DEVICE_ID_JOYPAD_RIGHT;
        Run(session);
        assert(host.markers[2] == warm);
        host.buttons[0] = 1u << RETRO_DEVICE_ID_JOYPAD_B;
        Run(session, 4);
        assert(host.markers[2] == locked);
        assert(host.audio_energy > 10000);
        host.buttons[0] = 0;
        Run(session, 8);
        const auto* sram = static_cast<const char*>(api.get_memory_data(RETRO_MEMORY_SAVE_RAM));
        const std::size_t save_size = api.get_memory_size(RETRO_MEMORY_SAVE_RAM);
        assert(sram && save_size > kGwSaveKey.size());
        assert(std::search(sram, sram + save_size, kGwSaveKey.begin(), kGwSaveKey.end()) != sram + save_size);
        api.reset();
        Run(session, 2);
        assert(host.markers[1] == locked); // Reset reinitializes gameplay and reads the retained lock.
        const fs::path save = session.SaveBase() + ".srm";
        assert(session.Close() && fs::file_size(save) == save_size);
        Open(session, api, launch);
        Run(session);
        assert(host.markers[1] == locked && session.Close());
        auto guest = launch;
        guest.save_directory = (base / "guest/saves").string();
        guest.settings_directory = (base / "guest/settings").string();
        Open(session, api, guest);
        Run(session);
        assert(host.markers[1] == warm && session.Close());
        Open(session, api, launch);
        Run(session);
        assert(host.markers[1] == locked && session.Close());
        assert(!fs::exists(launch.system_directory));
    }
    if (argc >= 5) CheckPacked(api, launch, argv[4]); // standalone BZip2 .mgw
    const auto zip_dir = base / "zip";
    fs::create_directories(zip_dir);
    const auto zip = zip_dir / "orbital-survey.zip";
    const auto original = DiagnosticGw();
    mz_zip_archive writer{};
    assert(mz_zip_writer_init_file(&writer, zip.c_str(), 0));
    assert(mz_zip_writer_add_mem(&writer, "cartridges/orbital-survey.mgw", original.data(), original.size(), 6));
    assert(mz_zip_writer_finalize_archive(&writer) && mz_zip_writer_end(&writer));
    CheckPacked(api, launch, zip);
    if (argc == 6) CheckPacked(api, launch, fs::path(argv[5]) / (std::string(kGwFixtureName) + ".7z"));
    dlclose(library);
    std::cout << "PASS: Orbital Survey, RGB565, two joypads, pointer, audio, reset, first-frame SRAM reload and profile isolation ("
              << argv[3] << ")\n";
}
