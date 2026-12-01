// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#include "diagnostic_satellaview.h"
#include "retro_archive_check.h"
#include "retro_inspect_check.h"
#include <cstdlib>
#include <cstring>
#include <dlfcn.h>

using namespace Nightshade::Retro;
using namespace Nightshade::Retro::Test;
namespace fs = std::filesystem;

namespace {
struct SatellaviewHost final : Host {
    unsigned frames = 0;
    std::uint64_t samples = 0, audio_energy = 0;
    std::uint32_t center = 0;
    bool a_pressed = false;

    void Video(const Frame& frame) override {
        if (!frame.pixels) return;
        assert(frame.format == RETRO_PIXEL_FORMAT_XRGB8888 && frame.width == 256 && frame.height >= 208 &&
               frame.height <= 240 && frame.pitch >= frame.width * sizeof(std::uint32_t));
        const auto* row = static_cast<const std::uint8_t*>(frame.pixels) + (frame.height / 2) * frame.pitch;
        std::memcpy(&center, row + (frame.width / 2) * sizeof(center), sizeof(center));
        center &= 0xffffff;
        ++frames;
    }
    void Audio(std::span<const std::int16_t> audio, double rate) override {
        assert(rate >= 8000 && rate <= 384000 && audio.size() % 2 == 0);
        samples += audio.size() / 2;
        for (const auto sample : audio) audio_energy += std::abs(static_cast<int>(sample));
    }
    void PollInput() override {}
    std::int16_t Input(unsigned port, unsigned device, unsigned index, unsigned id) override {
        if (port || index || device != RETRO_DEVICE_JOYPAD || !a_pressed) return 0;
        if (id == RETRO_DEVICE_ID_JOYPAD_MASK) return 1 << RETRO_DEVICE_ID_JOYPAD_A;
        return id == RETRO_DEVICE_ID_JOYPAD_A;
    }
};

void WriteFixture(const fs::path& path, std::span<const std::uint8_t> bytes) {
    std::ofstream file(path, std::ios::binary);
    file.write(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    assert(file.good());
}

std::vector<std::uint8_t> ReadFixture(const fs::path& path) {
    std::ifstream file(path, std::ios::binary);
    assert(file.good());
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}

void RunFrames(Session& session, unsigned count) {
    while (count-- > 0) assert(session.Run());
}

void CheckSaves(const fs::path& path, unsigned boot_count, bool a_pressed, std::uint8_t flash_value) {
    const auto collection = ReadFixture(path);
    assert(collection.size() > 72 && std::memcmp(collection.data(), "NSFILES1", 8) == 0);
    SaveFiles files;
    assert(files.Decode({collection.begin() + 72, collection.end()}));
    assert(files.Files().size() == 2);
    const auto& sram = files.Files().at("satellaview.srm");
    const auto& flash = files.Files().at("satellaview.bs");
    assert(sram.size() == 8192 && sram[0] == boot_count && sram[1] == a_pressed && sram[4] == 0x6e);
    assert(flash.size() == 1024 * 1024 && flash[kSatellaviewFlashByte] == flash_value);
}

std::uint8_t* WorkRam(const Api& api) {
    auto* bytes = static_cast<std::uint8_t*>(api.get_memory_data(RETRO_MEMORY_SYSTEM_RAM));
    assert(bytes && api.get_memory_size(RETRO_MEMORY_SYSTEM_RAM) == 128 * 1024);
    assert(!api.get_memory_data(RETRO_MEMORY_SAVE_RAM) && !api.get_memory_size(RETRO_MEMORY_SAVE_RAM));
    return bytes;
}

void CheckMapper(const Api& api, std::uint8_t flash_before, bool a_pressed) {
    const auto* ram = WorkRam(api);
    assert(ram[kSatellaviewPackMarker] == kSatellaviewPackValue);
    assert(ram[kSatellaviewPsRamMarker] == (a_pressed ? kSatellaviewPsRamPressed : kSatellaviewPsRamValue));
    assert(ram[kSatellaviewFlashBefore] == flash_before);
    assert(ram[kSatellaviewFlashAfter] == (a_pressed ? kSatellaviewFlashPressed : kSatellaviewFlashValue));
    assert(ram[2] == a_pressed);
}
}

int main(int argc, char** argv) {
    if (argc == 3 && std::string_view(argv[1]) == "--write-archive-fixtures") {
        const fs::path output = argv[2];
        fs::create_directories(output);
        WriteFixture(output / "diagnostic.bs", DiagnosticSatellaviewPack());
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
    api.save_files = reinterpret_cast<decltype(api.save_files)>(dlsym(library, "retro_nightshade_save_files"));
    assert(api.save_files);

    const fs::path base = argv[2];
    const auto firmware_path = base / "bios/BS-X.bin";
    fs::create_directories(firmware_path.parent_path());
    const Launch launch{(base / "diagnostic.bs").string(), "nightshade-system:satellaview:test:diagnostic.bs",
        "mesens", argv[3], (base / "bios").string(), (base / "profile-one/saves").string(),
        {{"mesen-s_ramstate", "All 0s"}}, (base / "profile-one/settings").string()};
    const auto cartridge = DiagnosticSatellaviewPack();
    const auto firmware = DiagnosticBsxFirmware();
    WriteFixture(launch.game_path, cartridge);
    auto metadata = launch;
    metadata.save_directory = (base / "metadata/saves").string();
    CheckInspection(api, metadata);

    SatellaviewHost host;
    {
        Session session(host);
        assert(!session.Open(api, launch) && !session.Run()); // no BIOS
        WriteFixture(firmware_path, std::span(firmware).first(0x8000));
        assert(!session.Open(api, launch) && !session.Run()); // wrong BIOS size
        auto bad_firmware = firmware;
        bad_firmware[0x7fd6] = 2; // same size but not a BS-X cartridge
        WriteFixture(firmware_path, bad_firmware);
        assert(!session.Open(api, launch) && !session.Run());
        assert(!fs::exists(launch.save_directory) || fs::is_empty(launch.save_directory));
        WriteFixture(firmware_path, firmware);

        auto invalid = launch;
        invalid.game_path = (base / "bad-pack.bs").string();
        invalid.game_key = "nightshade-system:satellaview:test:bad-pack.bs";
        const std::array<std::uint8_t, 1> too_short{0xff};
        WriteFixture(invalid.game_path, too_short);
        assert(!session.Open(api, invalid) && !session.Run());
        invalid.game_path = (base / "ordinary.sfc").string();
        invalid.game_key = "nightshade-system:satellaview:test:ordinary.sfc";
        WriteFixture(invalid.game_path, DiagnosticSNES());
        assert(!session.Open(api, invalid) && !session.Run());
        fs::remove(base / "bad-pack.bs");

        if (!OpenArchive(session, api, launch)) return 1;
        RunFrames(session, 80);
        CheckMapper(api, 0xff, false);
        assert(host.frames > 60 && host.samples > 20'000 && host.audio_energy > 10'000 && host.center != 0);
        const auto blue = host.center;
        const fs::path profile_save = session.SaveBase() + ".savefs";
        assert(session.SaveRam() && session.SaveState(0));
        CheckSaves(profile_save, 1, false, kSatellaviewFlashValue);

        host.a_pressed = true;
        RunFrames(session, 4);
        CheckMapper(api, 0xff, true);
        assert(host.center != blue);
        host.a_pressed = false;
        assert(session.LoadState(0));
        RunFrames(session, 4);
        CheckMapper(api, 0xff, false); // the guest re-read both PSRAM and flash after state restore
        assert(host.center == blue);

        const auto old_save = ReadFixture(profile_save);
        const fs::path blocker = profile_save.string() + ".pending";
        WriteFixture(blocker, too_short);
        host.a_pressed = true;
        RunFrames(session, 4);
        assert(!session.SaveRam() && ReadFixture(profile_save) == old_save);
        assert(fs::remove(blocker) && session.SaveRam() && session.Close());
        CheckSaves(profile_save, 1, true, kSatellaviewFlashPressed);

        host.a_pressed = false;
        assert(OpenArchive(session, api, launch));
        RunFrames(session, 4);
        assert(WorkRam(api)[kSatellaviewFlashBefore] == kSatellaviewFlashPressed);
        assert(WorkRam(api)[kSatellaviewFlashAfter] == kSatellaviewFlashPressed);
        assert(session.Close());
        CheckSaves(profile_save, 2, false, kSatellaviewFlashPressed);

        auto separate = launch;
        separate.save_directory = (base / "profile-two/saves").string();
        separate.settings_directory = (base / "profile-two/settings").string();
        assert(OpenArchive(session, api, separate) && !session.LoadState(0));
        RunFrames(session, 4);
        CheckMapper(api, 0xff, false);
        const auto separate_save = session.SaveBase() + ".savefs";
        assert(session.Close());
        CheckSaves(separate_save, 1, false, kSatellaviewFlashValue);
        CheckSaves(profile_save, 2, false, kSatellaviewFlashPressed);

        auto slotted = launch;
        slotted.game_path = (base / "slotted.sfc").string();
        slotted.game_key = "nightshade-system:satellaview:test:slotted.sfc";
        slotted.system_directory = (base / "slotted-no-bios").string();
        const auto slot_data = DiagnosticSlottedSatellaview();
        WriteFixture(slotted.game_path, slot_data);
        assert(OpenArchive(session, api, slotted));
        RunFrames(session, 20);
        assert(WorkRam(api)[kSatellaviewFlashBefore] == 0xff &&
               WorkRam(api)[kSatellaviewFlashAfter] == kSatellaviewFlashValue);
        const auto slot_save = session.SaveBase() + ".savefs";
        assert(session.Close());
        assert(!fs::exists(slotted.system_directory) || fs::is_empty(slotted.system_directory));
        CheckSaves(slot_save, 1, false, kSatellaviewFlashValue);
        assert(ReadFixture(slotted.game_path) == slot_data);

        CheckZip(api, host, launch, "diagnostic.bs", cartridge);
        if (argc == 5) Check7z(api, host, launch, fs::path(argv[4]) / "diagnostic.bs.7z");
        assert(ReadFixture(launch.game_path) == cartridge && ReadFixture(firmware_path) == firmware);
        for (const auto& entry : fs::recursive_directory_iterator(base)) {
            const auto extension = entry.path().extension();
            assert(extension != ".srm" && extension != ".sav" && extension != ".virtual");
            if (extension == ".bs") assert(entry.path() == fs::path(launch.game_path));
        }
    }
    dlclose(library);
    std::cout << "PASS: Satellaview original pack execution, PSRAM and flash commands, frame/audio/input, state restore, "
                 "firmware rejection, slotted cartridge startup, atomic saves and per-profile SRAM/flash isolation (" << argv[3] << ")\n";
}
