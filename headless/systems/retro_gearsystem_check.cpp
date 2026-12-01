// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#include "diagnostic_gearsystem.h"
#include "retro_archive_check.h"
#include "retro_inspect_check.h"
#include <cassert>
#include <cstring>
#include <dlfcn.h>

using namespace Nightshade::Retro;
using namespace Nightshade::Retro::Test;
namespace fs = std::filesystem;

namespace {
struct GearHost final : Host {
    unsigned frames = 0, width = 0, height = 0;
    bool red = false, green = false;
    std::uint16_t center = 0;
    std::uint64_t audio_energy = 0;
    std::array<std::uint16_t, 2> buttons{};

    void Video(const Frame& frame) override {
        if (!frame.pixels) return;
        assert(frame.format == RETRO_PIXEL_FORMAT_RGB565 && frame.pitch >= frame.width * 2);
        width = frame.width;
        height = frame.height;
        ++frames;
        const auto* pixels = static_cast<const std::uint8_t*>(frame.pixels);
        std::memcpy(&center, pixels + height / 2 * frame.pitch + width / 2 * 2, sizeof(center));
        for (unsigned y = height * 2 / 5; y < height * 3 / 5; y += 4) {
            for (unsigned x = width * 2 / 5; x < width * 3 / 5; x += 4) {
                std::uint16_t value;
                std::memcpy(&value, pixels + y * frame.pitch + x * 2, sizeof(value));
                red |= (value & 0xf800) > 0xa000 && (value & 0x07ff) < 0x0100;
                green |= (value & 0x07e0) > 0x0500 && (value & 0xf81f) < 0x0800;
            }
        }
    }
    void Audio(std::span<const std::int16_t> samples, double rate) override {
        assert(rate == 44100.0 && samples.size() % 2 == 0);
        for (auto sample : samples) audio_energy += std::abs(static_cast<int>(sample));
    }
    void PollInput() override {}
    std::int16_t Input(unsigned port, unsigned device, unsigned index, unsigned id) override {
        if (port >= buttons.size() || index || device != RETRO_DEVICE_JOYPAD) return 0;
        if (id == RETRO_DEVICE_ID_JOYPAD_MASK) return static_cast<std::int16_t>(buttons[port]);
        return id < 16 && (buttons[port] & (1u << id));
    }
    void Message(const std::string& text) override { std::cerr << text << '\n'; }
};

void Write(const fs::path& path, const std::vector<std::uint8_t>& bytes) {
    fs::create_directories(path.parent_path());
    std::ofstream file(path, std::ios::binary);
    file.write(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    assert(file.good());
}

void Run(Session& session, unsigned frames) {
    while (frames-- > 0) assert(session.Run());
}

void CheckSystem(Api api, const fs::path& base, std::string_view revision, bool handheld, const fs::path& seven_zip) {
    const std::string system = handheld ? "gamegear" : "mastersystem";
    const std::string filename = handheld ? "diagnostic.gg" : "diagnostic.sms";
    const auto rom = DiagnosticGearsystem(handheld);
    const auto rom_path = base / system / filename;
    Write(rom_path, rom);
    const Launch launch{rom_path.string(), "nightshade-system:" + system + ":test:" + filename,
        "gearsystem", std::string(revision), (base / system / "bios").string(), (base / "profile-one/saves").string(),
        {}, (base / "profile-one/settings").string()};
    if (!handheld) CheckInspection(api, launch);

    GearHost host;
    Session session(host);
    const auto open = [&](const Launch& item) {
        const auto opened = session.Open(api, item);
        if (!opened) std::cerr << session.Error() << '\n';
        assert(opened);
    };
    const auto memory = [&](unsigned id, std::size_t size) {
        auto* ram = static_cast<std::uint8_t*>(api.get_memory_data(id));
        assert(ram && api.get_memory_size(id) == size);
        return ram;
    };
    const auto work = [&] { return memory(RETRO_MEMORY_SYSTEM_RAM, 0x2000); };
    const auto cart = [&] { return memory(RETRO_MEMORY_SAVE_RAM, kGearBatterySize); };
    const auto pressed = [&](unsigned button) { host.buttons[0] = 1u << button; Run(session, 4); };
    const auto released = [&] { host.buttons[0] = 0; Run(session, 4); };
    open(launch);
    Run(session, 12);
    const std::array<std::uint8_t, 4> marker{'N', 'S', std::uint8_t(handheld ? 'G' : 'M'), '1'};
    assert(std::equal(marker.begin(), marker.end(), work()));
    assert(host.frames >= 12 && host.red && host.audio_energy > 10000);
    assert(host.width == (handheld ? 160u : 256u) && host.height == (handheld ? 144u : 192u));
    assert(work()[kGearPad] == 0x30 && work()[kGearSavedAtBoot] == 0xff);
    assert(work()[kGearPad2] == 0x0c);

    host.buttons[1] = 1u << RETRO_DEVICE_ID_JOYPAD_B;
    Run(session, 4);
    assert(work()[kGearPad2] == (handheld ? 0x0c : 0x08) && work()[kGearPad] == 0x30);
    host.buttons[1] = 0;
    Run(session, 4);
    assert(work()[kGearPad2] == 0x0c);

    pressed(RETRO_DEVICE_ID_JOYPAD_B);
    assert(work()[kGearPad] == 0x20 && host.green && cart()[kGearBattery] == GearSaveValue(handheld));
    pressed(RETRO_DEVICE_ID_JOYPAD_A);
    assert(work()[kGearPad] == 0x10);
    released();
    assert(work()[kGearPad] == 0x30 && work()[kGearStart] == (handheld ? 0x80 : 0));
    pressed(RETRO_DEVICE_ID_JOYPAD_START);
    assert(work()[kGearStart] == (handheld ? 0 : 1));
    released();
    assert(work()[kGearStart] == (handheld ? 0x80 : 1));

    work()[kGearState] = 0x39;
    assert(session.SaveState(0));
    work()[kGearState] = 0x72;
    assert(session.LoadState(0) && work()[kGearState] == 0x39);
    api.reset();
    Run(session, 12);
    assert(work()[kGearState] == 0 && work()[kGearSavedAtBoot] == GearSaveValue(handheld));
    const fs::path save = session.SaveBase() + ".srm";
    assert(session.Close() && fs::file_size(save) == kGearBatterySize);

    open(launch);
    Run(session, 12);
    assert(work()[kGearSavedAtBoot] == GearSaveValue(handheld));
    assert(cart()[kGearBattery] == GearSaveValue(handheld));
    assert(session.LoadState(0) && work()[kGearState] == 0x39 && session.Close());

    auto other = launch;
    other.save_directory = (base / "profile-two/saves").string();
    other.settings_directory = (base / "profile-two/settings").string();
    open(other);
    Run(session, 12);
    assert(work()[kGearSavedAtBoot] == 0xff && cart()[kGearBattery] == 0xff);
    assert(!session.LoadState(0) && session.Close());
    std::ifstream saved(save, std::ios::binary);
    saved.seekg(kGearBattery);
    assert(saved.get() == GearSaveValue(handheld));

    auto playback = launch;
    playback.save_directory = (base / "playback" / system / "saves").string();
    playback.settings_directory = (base / "playback" / system / "settings").string();
    playback.save_profile_key = "playback-proof";
    assert(session.InspectOptions(api, playback) && !session.TimeControlsEnabled());
    assert(session.SaveOption("nightshade_time_controls", "on"));
    open(playback);
    assert(session.TimeControlsEnabled() && !session.RewindFrame());
    Run(session, 32);
    work()[kGearState] = 0x39;
    Run(session, 4);
    const auto original_pixel = host.center;
    const auto original_audio = host.audio_energy;
    assert(original_pixel && work()[kGearPad] == 0x30 && cart()[kGearBattery] == 0xff);
    const fs::path timed_save = session.SaveBase() + ".srm";
    const auto read_save = [&] {
        std::ifstream input(timed_save, std::ios::binary);
        assert(input.good());
        return std::vector<std::uint8_t>(std::istreambuf_iterator<char>(input), {});
    };
    assert(session.SaveRam());
    const auto initial_bytes = read_save();

    work()[kGearState] = 0x72;
    host.buttons[0] = 1u << RETRO_DEVICE_ID_JOYPAD_B;
    for (unsigned frame = 0; frame < 2; ++frame) assert(session.Run(Playback::fast_forward));
    for (unsigned frame = 0; frame < 2; ++frame) assert(session.Run(Playback::slow_motion));
    assert(host.center != original_pixel && host.audio_energy == original_audio && work()[kGearState] == 0x72 &&
           work()[kGearPad] == 0x20 && cart()[kGearBattery] == GearSaveValue(handheld));
    assert(session.SaveRam());
    const auto newer_bytes = read_save();
    assert(newer_bytes != initial_bytes);
    const auto displayed = host.frames;
    assert(session.RewindFrame() && host.frames == displayed + 1 && host.center == original_pixel);
    assert(host.audio_energy == original_audio && work()[kGearState] == 0x39 && work()[kGearPad] == 0x30 &&
           cart()[kGearBattery] == 0xff && read_save() == newer_bytes);
    host.buttons[0] = 0;
    assert(session.Run() && host.audio_energy > original_audio);
    assert(session.Close() && read_save() == initial_bytes);
    open(playback);
    assert(std::memcmp(cart(), initial_bytes.data(), initial_bytes.size()) == 0 && session.Close());
    std::ifstream source(rom_path, std::ios::binary);
    assert(std::vector<std::uint8_t>(std::istreambuf_iterator<char>(source), {}) == rom);
    std::cout << "PASS: " << system << " held playback, picture and Z80 work RAM rewind, atomic cartridge save and audio resume\n";

    GearHost archive_host;
    CheckZip(api, archive_host, launch, filename, rom);
    if (!seven_zip.empty()) Check7z(api, archive_host, launch, seven_zip / (filename + ".7z"));
    std::cout << "PASS: " << (handheld ? "Game Gear" : "Master System")
              << " RGB565, stereo PSG, Buttons 1/2, " << (handheld ? "Start" : "Pause NMI")
              << (handheld ? ", neutral P2" : ", isolated P2")
              << ", reset/state and battery save reload/profile isolation (" << revision << ")\n";
}
} // namespace

int main(int argc, char** argv) {
    if (argc == 3 && std::string_view(argv[1]) == "--write-archive-fixtures") {
        const fs::path output(argv[2]);
        Write(output / "diagnostic.sms", DiagnosticGearsystem(false));
        Write(output / "diagnostic.gg", DiagnosticGearsystem(true));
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
    const auto seven_zip = argc == 5 ? fs::path(argv[4]) : fs::path{};
    CheckSystem(api, argv[2], argv[3], false, seven_zip);
    CheckSystem(api, argv[2], argv[3], true, seven_zip);
    dlclose(library);
}
