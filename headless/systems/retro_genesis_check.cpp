// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#include "diagnostic_genesis.h"
#include "retro_archive_check.h"
#include "retro_inspect_check.h"
#include <dlfcn.h>

using namespace Nightshade::Retro;
using namespace Nightshade::Retro::Test;
namespace fs = std::filesystem;

namespace {
bool Red(std::uint32_t v) { return ((v >> 16) & 255) > 140 && (v & 0xffff) < 0x5a5a; }
bool Green(std::uint32_t v) { return ((v >> 8) & 255) > 140 && ((v >> 16) & 255) < 90 && (v & 255) < 90; }
bool Blue(std::uint32_t v) { return (v & 255) > 140 && (v & 0xffff00) < 0x5a5a00; }
bool Yellow(std::uint32_t v) { return ((v >> 16) & 255) > 140 && ((v >> 8) & 255) > 140 && (v & 255) < 90; }

struct GenesisHost final : Host {
    std::array<std::uint16_t, 2> buttons{};
    unsigned frames = 0;
    std::uint32_t left = 0, right = 0;
    std::uint64_t audio_energy = 0;
    bool saw_idle_panels = false;

    void Video(const Frame& frame) override {
        if (!frame.pixels || frame.width < 280 || frame.height < 180) return;
        assert(frame.format == RETRO_PIXEL_FORMAT_XRGB8888 && frame.pitch >= frame.width * 4);
        const auto* line = static_cast<const std::uint8_t*>(frame.pixels) + frame.height / 2 * frame.pitch;
        std::memcpy(&left, line + frame.width / 4 * 4, 4);
        std::memcpy(&right, line + frame.width * 3 / 4 * 4, 4);
        saw_idle_panels |= Red(left) && Blue(right);
        ++frames;
    }
    void Audio(std::span<const std::int16_t> samples, double rate) override {
        assert(rate >= 32000 && rate <= 96000 && samples.size() % 2 == 0);
        for (auto sample : samples) audio_energy += std::abs(static_cast<int>(sample));
    }
    void PollInput() override {}
    std::int16_t Input(unsigned port, unsigned device, unsigned index, unsigned id) override {
        if (port >= buttons.size() || device != RETRO_DEVICE_JOYPAD || index) return 0;
        if (id == RETRO_DEVICE_ID_JOYPAD_MASK) return static_cast<std::int16_t>(buttons[port]);
        return id < 16 && (buttons[port] & (1u << id));
    }
    void Message(const std::string& text) override { std::cerr << text << '\n'; }
};

void Run(Session& session, unsigned count = 1) {
    while (count-- > 0) assert(session.Run());
}

void Open(Session& session, const Api& api, const Launch& launch) {
    const auto opened = session.Open(api, launch);
    if (!opened) std::cerr << launch.game_path << ": " << session.Error() << '\n';
    assert(opened);
}

void CheckDisc(const Api& api, const fs::path& base, const std::string& revision, const fs::path& chd = {}) {
    const auto disc = chd.empty() ? WriteGenesisDisc(base / "disc") : chd;
    const auto firmware = base / "bios/bios_CD_U.bin";
    const Launch launch{disc.string(), "nightshade-system:segacd:test:" + disc.filename().string(), "blastem", revision,
        firmware.parent_path().string(), (base / "owner/saves").string(), {}, (base / "owner/settings").string()};
    GenesisHost host;
    Session session(host);
    assert(!session.Open(api, launch) && !fs::exists(launch.save_directory));
    GenesisFixture::Write(firmware, DiagnosticGenesis(true));
    const auto boot = [&] {
        Open(session, api, launch);
        assert(!session.TimeControlsEnabled() && !session.AllowsPlayback(Playback::fast_forward) &&
               !session.AllowsPlayback(Playback::slow_motion) && !session.AllowsPlayback(Playback::rewind) &&
               !session.RewindFrame());
        const auto settings = session.Options();
        assert(std::none_of(settings.begin(), settings.end(), [](const auto& option) {
            return option.key == "nightshade_time_controls";
        }));
        const auto word = [&](std::size_t offset) {
            const auto* ram = api.get_memory_data(RETRO_MEMORY_SYSTEM_RAM);
            assert(ram && api.get_memory_size(RETRO_MEMORY_SYSTEM_RAM) == 0x10000);
            return GenesisWorkWord(ram, offset);
        };
        unsigned frames = 0;
        while (frames < 1200 && word(kGenesisDiscProgress) != 0x1004) {
            Run(session);
            ++frames;
        }
        if (word(kGenesisDiscProgress) != 0x1004) {
            std::cerr << "Sega CD guest progress 0x" << std::hex << word(kGenesisDiscProgress)
                      << ", marker 0x" << word(kGenesisDiscMarker) << ", 0x" << word(kGenesisDiscMarker + 2)
                      << ", TOC 0x" << word(kGenesisDiscProgress + 2)
                      << ", 0x" << word(kGenesisDiscProgress + 4) << std::dec << '\n';
        }
        assert(word(kGenesisDiscProgress) == 0x1004);
        assert(word(kGenesisDiscMarker) == 0x4e51 && word(kGenesisDiscMarker + 2) == 0x4344);
        assert(word(kGenesisDiscProgress + 2) == 1 && word(kGenesisDiscProgress + 4) == 2);
        assert(host.frames && Red(host.left) && Blue(host.right) && host.audio_energy > 10000);
        return frames;
    };
    const auto bram = [&] {
        auto* bytes = static_cast<std::uint8_t*>(api.get_memory_data(RETRO_MEMORY_SAVE_RAM));
        assert(bytes && api.get_memory_size(RETRO_MEMORY_SAVE_RAM) == 8192);
        return bytes;
    };
    const auto boot_frames = boot();
    assert(bram()[kGenesisSave] != kGenesisSaveValue);
    host.buttons[0] = 1u << RETRO_DEVICE_ID_JOYPAD_B;
    Run(session, 5);
    assert(Green(host.left) && bram()[kGenesisSave] == kGenesisSaveValue);
    host.buttons[0] = 0;
    Run(session, 5);
    assert(session.SaveState(0));
    assert(session.Close());
    boot();
    assert(bram()[kGenesisSave] == kGenesisSaveValue);
    assert(session.LoadState(0) && session.Close());
    std::cout << "PASS: Sega CD " << (chd.empty() ? "CUE" : "CHD")
              << ", two-track TOC and actual guest MODE1 payload, original firmware, PSG, state and BRAM reload ("
              << revision << ", first boot " << boot_frames << " frames)\n";
}
} // namespace

int main(int argc, char** argv) {
    if (argc == 3 && std::string_view(argv[1]) == "--write-archive-fixtures") {
        const auto rom = DiagnosticGenesis();
        GenesisFixture::Write(fs::path(argv[2]) / "dual-survey.md", rom);
        GenesisFixture::Write(fs::path(argv[2]) / "dual-survey.smd", GenesisSmd(rom));
        return 0;
    }
    if (argc == 3 && std::string_view(argv[1]) == "--write-segacd-fixtures") {
        WriteGenesisDisc(argv[2]);
        return 0;
    }
    assert(argc >= 4 && argc <= 8);
    bool check_disc = false;
    fs::path seven_zip, chd;
    for (int i = 4; i < argc; ++i) {
        if (std::string_view(argv[i]) == "--segacd") check_disc = true;
        else if (std::string_view(argv[i]) == "--chd") {
            assert(i + 1 < argc);
            chd = argv[++i];
        }
        else seven_zip = argv[i];
    }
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

    const fs::path base(argv[2]), cartridge = base / "games/dual-survey.md";
    const auto rom = DiagnosticGenesis();
    GenesisFixture::Write(cartridge, rom);
    const Launch launch{cartridge.string(), "nightshade-system:genesis:test:dual-survey.md", "blastem", argv[3],
        (base / "bios").string(), (base / "owner/saves").string(), {}, (base / "owner/settings").string()};
    CheckInspection(api, launch);
    {
        GenesisHost host;
        Session session(host);
        const auto memory = [&](unsigned id, std::size_t size) {
            auto* bytes = static_cast<std::uint8_t*>(api.get_memory_data(id));
            assert(bytes && api.get_memory_size(id) == size);
            return bytes;
        };
        const auto ram = [&] { return memory(RETRO_MEMORY_SYSTEM_RAM, 0x10000); };
        const auto work = [&](std::size_t offset) { return GenesisWorkWord(ram(), offset); };
        const auto mutate = [&](std::size_t offset, std::uint16_t value) { SetGenesisWorkWord(ram(), offset, value); };
        const auto save_ram = [&] { return memory(RETRO_MEMORY_SAVE_RAM, kGenesisSaveSize); };
        const auto boot = [&] {
            Run(session, 16);
            assert(work(kGenesisMarker) == 0x4e53 && work(kGenesisMarker + 2) == 0x4d44);
            assert(work(kGenesisPad1) == 0x10 && work(kGenesisPad2) == 0x10);
            assert(Red(host.left) && Blue(host.right));
        };
        Open(session, api, launch);
        boot();
        assert(host.frames >= 10 && host.audio_energy > 10000 && work(kGenesisSavedAtBoot) == 0);
        host.buttons[1] = 1u << RETRO_DEVICE_ID_JOYPAD_B; // Genesis A through the standard RetroPad map
        Run(session, 5);
        assert(work(kGenesisPad1) == 0x10 && work(kGenesisPad2) == 0);
        assert(Red(host.left) && Yellow(host.right) && save_ram()[kGenesisSave] == 0);
        host.buttons[1] = 0;
        host.buttons[0] = 1u << RETRO_DEVICE_ID_JOYPAD_B;
        Run(session, 5);
        assert(work(kGenesisPad1) == 0 && work(kGenesisPad2) == 0x10);
        assert(Green(host.left) && Blue(host.right));
        assert(save_ram()[kGenesisSave] == kGenesisSaveValue && save_ram()[kGenesisSave - 1] == 0xff);
        host.buttons[0] = 0;
        Run(session, 5);
        assert(Red(host.left) && Blue(host.right));

        mutate(kGenesisState, 0x35);
        assert(session.SaveState(0));
        mutate(kGenesisState, 0x87);
        assert(session.LoadState(0) && work(kGenesisState) == 0x35);
        api.reset();
        boot();
        assert(work(kGenesisState) == 0 && work(kGenesisSavedAtBoot) == kGenesisSaveValue);
        const fs::path save = session.SaveBase() + ".srm";
        assert(session.Close() && fs::file_size(save) == kGenesisSaveSize);
        Open(session, api, launch);
        boot();
        assert(work(kGenesisSavedAtBoot) == kGenesisSaveValue);
        assert(session.LoadState(0) && work(kGenesisState) == 0x35 && session.Close());
        auto other = launch;
        other.save_directory = (base / "other/saves").string();
        other.settings_directory = (base / "other/settings").string();
        Open(session, api, other);
        boot();
        assert(work(kGenesisSavedAtBoot) == 0 && save_ram()[kGenesisSave] == 0);
        assert(!session.LoadState(0) && session.Close());
        std::ifstream owner(save, std::ios::binary);
        owner.seekg(kGenesisSave);
        assert(owner.get() == kGenesisSaveValue);
        assert(!fs::exists(launch.system_directory));

        auto playback = launch;
        playback.settings_directory = (base / "playback/settings").string();
        playback.save_directory = (base / "playback/saves").string();
        playback.save_profile_key = "playback-proof";
        assert(session.InspectOptions(api, playback) && !session.TimeControlsEnabled());
        assert(session.SaveOption("nightshade_time_controls", "on"));
        Open(session, api, playback);
        assert(session.TimeControlsEnabled() && !session.RewindFrame());
        boot();
        Run(session, 16);
        mutate(kGenesisState, 0x39);
        Run(session, 4);
        const auto original_left = host.left, original_right = host.right;
        const auto original_audio = host.audio_energy;
        const fs::path playback_save = session.SaveBase() + ".srm";
        const auto read_save = [&] {
            std::ifstream input(playback_save, std::ios::binary);
            assert(input.good());
            return std::vector<std::uint8_t>(std::istreambuf_iterator<char>(input), {});
        };
        assert(save_ram()[kGenesisSave] == 0 && session.SaveRam());
        const auto initial_bytes = read_save();
        mutate(kGenesisState, 0x72);
        host.buttons[0] = 1u << RETRO_DEVICE_ID_JOYPAD_B;
        for (unsigned frame = 0; frame < 2; ++frame) assert(session.Run(Playback::fast_forward));
        for (unsigned frame = 0; frame < 2; ++frame) assert(session.Run(Playback::slow_motion));
        assert(Green(host.left) && Blue(host.right) && host.audio_energy == original_audio &&
               work(kGenesisPad1) == 0 && work(kGenesisState) == 0x72 && save_ram()[kGenesisSave] == kGenesisSaveValue);
        const std::vector<std::uint8_t> current_sram(save_ram(), save_ram() + kGenesisSaveSize);
        assert(current_sram != initial_bytes);

        const auto displayed = host.frames;
        assert(session.RewindFrame() && host.frames == displayed + 1 && host.left == original_left && host.right == original_right);
        assert(work(kGenesisState) == 0x39 && work(kGenesisPad1) == 0x10 && host.audio_energy == original_audio);
        // BlastEm restores CPU/video state and preserves independent cartridge SRAM.
        assert(std::memcmp(save_ram(), current_sram.data(), current_sram.size()) == 0 && read_save() == initial_bytes);
        host.buttons[0] = 0;
        assert(session.Run() && host.audio_energy > original_audio && work(kGenesisPad1) == 0x10);
        assert(session.Close() && read_save() == current_sram);
        Open(session, api, playback);
        assert(!session.RewindFrame());
        boot();
        assert(work(kGenesisSavedAtBoot) == kGenesisSaveValue && session.Close());
        std::ifstream source(cartridge, std::ios::binary);
        assert(std::vector<std::uint8_t>(std::istreambuf_iterator<char>(source), {}) == rom);
        std::cout << "PASS: Genesis opt-in playback, displayed panels and 68000 work RAM rewind, cartridge SRAM policy and audio resume\n";
    }
    GenesisHost archived;
    CheckZip(api, archived, launch, cartridge.filename().string(), rom);
    assert(archived.saw_idle_panels);
    if (!seven_zip.empty()) {
        archived.saw_idle_panels = false;
        Check7z(api, archived, launch, seven_zip / "dual-survey.md.7z");
        assert(archived.saw_idle_panels);
    }
    const auto smd = GenesisSmd(rom);
    const auto smd_path = cartridge.parent_path() / "dual-survey.smd";
    GenesisFixture::Write(smd_path, smd);
    auto smd_launch = launch;
    smd_launch.game_path = smd_path.string();
    smd_launch.game_key = "nightshade-system:genesis:test:dual-survey.smd";
    {
        GenesisHost host;
        Session session(host);
        Open(session, api, smd_launch);
        Run(session, 16);
        const auto* ram = api.get_memory_data(RETRO_MEMORY_SYSTEM_RAM);
        assert(ram && GenesisWorkWord(ram, kGenesisMarker) == 0x4e53);
        assert(Red(host.left) && Blue(host.right) && host.audio_energy > 10000 && session.Close());
    }
    std::cout << "PASS: unsplit Genesis SMD cartridge deinterleaving and playback\n";
    archived.saw_idle_panels = false;
    CheckZip(api, archived, smd_launch, smd_path.filename().string(), smd);
    assert(archived.saw_idle_panels);
    if (!seven_zip.empty()) {
        archived.saw_idle_panels = false;
        Check7z(api, archived, smd_launch, seven_zip / "dual-survey.smd.7z");
        assert(archived.saw_idle_panels);
    }
    std::cout << "PASS: Genesis dual-survey cartridge, XRGB8888, PSG, isolated controllers, reset, state and cartridge SRAM profiles ("
              << argv[3] << ")\n";
    if (check_disc) CheckDisc(api, base / "segacd", argv[3]);
    if (!chd.empty()) CheckDisc(api, base / "segacd-chd", argv[3], chd);
    dlclose(library);
}
