// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#include "diagnostic_pce.h"
#include "retro_archive_check.h"
#include "retro_inspect_check.h"
#include <array>
#include <cstring>
#include <dlfcn.h>

using namespace Nightshade::Retro;
using namespace Nightshade::Retro::Test;
namespace fs = std::filesystem;

namespace {
struct PceHost final : Host {
    unsigned frames = 0;
    std::uint64_t audio_energy = 0;
    bool red = false, green = false;
    std::uint16_t buttons = 0;
    const Api* probe_api = nullptr;
    std::uint8_t bank_value = 0;

    void Video(const Frame& frame) override {
        if (!frame.pixels || frame.width < 240 || frame.height < 170) return;
        if (probe_api) {
            const auto* ram = static_cast<const std::uint8_t*>(probe_api->get_memory_data(RETRO_MEMORY_SYSTEM_RAM));
            if (ram && ram[0] == 'N' && ram[1] == 'P') bank_value = ram[kPceBankProbe];
        }
        const bool wide = frame.format == RETRO_PIXEL_FORMAT_XRGB8888;
        const unsigned stride = wide ? 4 : 2;
        assert(frame.pitch >= frame.width * stride);
        for (unsigned y = frame.height / 3; y < frame.height * 2 / 3; y += 5) {
            const auto* row = static_cast<const std::uint8_t*>(frame.pixels) + y * frame.pitch;
            for (unsigned x = frame.width / 3; x < frame.width * 2 / 3; x += 5) {
                std::uint32_t pixel = 0;
                std::memcpy(&pixel, row + x * stride, stride);
                const bool rgb565 = frame.format == RETRO_PIXEL_FORMAT_RGB565;
                const unsigned r = wide ? (pixel >> 16) & 255 : ((pixel >> (rgb565 ? 11 : 10)) & 31) * 8;
                const unsigned g = wide ? (pixel >> 8) & 255 : ((pixel >> 5) & (rgb565 ? 63 : 31)) * (rgb565 ? 4 : 8);
                const unsigned b = wide ? pixel & 255 : (pixel & 31) * 8;
                red |= r > 130 && g < 90 && b < 90;
                green |= g > 130 && r < 90 && b < 90;
            }
        }
        ++frames;
    }
    void Audio(std::span<const std::int16_t> samples, double rate) override {
        assert(rate > 32000 && rate <= 96000 && samples.size() % 2 == 0);
        for (auto sample : samples) audio_energy += std::abs(static_cast<int>(sample));
    }
    void PollInput() override {}
    std::int16_t Input(unsigned port, unsigned device, unsigned index, unsigned id) override {
        if (port || index || device != RETRO_DEVICE_JOYPAD) return 0;
        if (id == RETRO_DEVICE_ID_JOYPAD_MASK) return static_cast<std::int16_t>(buttons);
        return id < 16 && (buttons & (1u << id));
    }
    void Message(const std::string& text) override { std::cerr << text << '\n'; }
};

void Run(Session& session, unsigned count) {
    while (count-- > 0) assert(session.Run());
}

void CheckMedia(const Api& api, const fs::path& base, const std::string& revision, const fs::path& media,
                bool optical, const fs::path& seven_zip = {}) {
    const auto filename = media.filename().string();
    const bool supergrafx = media.extension() == ".sgx";
    const std::uint8_t expected_bank_value = supergrafx ? 0x33 : 0x71;
    const Launch launch{media.string(), "nightshade-system:pcengine:test:" + filename,
        "mednafen_pce", revision, (base / "bios").string(), (base / "one/saves").string(),
        {}, (base / "one/settings").string()};
    if (media.extension() == ".pce") CheckInspection(api, launch);
    PceHost host;
    Session session(host);
    const auto open = [&](const Launch& next) {
        const auto ok = session.Open(api, next);
        if (!ok) std::cerr << session.Error() << '\n';
        assert(ok);
    };
    const auto ram = [&] {
        auto* ptr = static_cast<std::uint8_t*>(api.get_memory_data(RETRO_MEMORY_SYSTEM_RAM));
        assert(ptr && api.get_memory_size(RETRO_MEMORY_SYSTEM_RAM) >= 8192);
        return ptr;
    };
    const auto backup = [&] {
        auto* ptr = static_cast<std::uint8_t*>(api.get_memory_data(RETRO_MEMORY_SAVE_RAM));
        assert(ptr && api.get_memory_size(RETRO_MEMORY_SAVE_RAM) == kPceBatterySize);
        return ptr;
    };
    const auto boot = [&] {
        const std::array<std::uint8_t, 4> marker{'N', 'P', std::uint8_t(optical ? 'D' : 'H'), '1'};
        for (unsigned i = 0; i < 240 && !std::equal(marker.begin(), marker.end(), ram()); ++i) Run(session, 1);
        assert(std::equal(marker.begin(), marker.end(), ram()));
        if (optical) assert(std::memcmp(ram() + kPceDiscMarker, "CD01", 4) == 0);
        Run(session, 10);
        assert(ram()[kPceBankProbe] == expected_bank_value);
    };
    if (optical) {
        auto none = launch;
        none.system_directory = (base / "no-firmware").string();
        none.save_directory = (base / "no-firmware/saves").string();
        assert(!session.Open(api, none) && !fs::exists(none.save_directory));
        PceFixture::Write(fs::path(launch.system_directory) / "syscard3.pce", DiagnosticPce(true));
    }
    open(launch);
    boot();
    assert(host.frames && host.red && host.audio_energy > 10000);
    assert(ram()[kPcePad] == 0x0f && ram()[kPceSavedAtBoot] == 0);
    host.buttons = 1u << RETRO_DEVICE_ID_JOYPAD_B;
    Run(session, 5);
    assert(ram()[kPcePad] == 0x0d && host.green && backup()[kPceBattery] == PceSaveValue(optical));
    host.buttons = 1u << RETRO_DEVICE_ID_JOYPAD_A;
    Run(session, 5);
    assert(ram()[kPcePad] == 0x0e);
    host.buttons = 1u << RETRO_DEVICE_ID_JOYPAD_START;
    Run(session, 5);
    assert(ram()[kPcePad] == 0x07);
    host.buttons = 0;
    Run(session, 5);
    assert(ram()[kPcePad] == 0x0f);
    ram()[kPceState] = 0x35;
    assert(session.SaveState(0));
    ram()[kPceState] = 0x75;
    assert(session.LoadState(0) && ram()[kPceState] == 0x35);
    api.reset();
    Run(session, 2);
    boot();
    assert(ram()[kPceState] == 0 && ram()[kPceSavedAtBoot] == PceSaveValue(optical));
    const fs::path save = session.SaveBase() + ".srm";
    assert(session.Close() && fs::file_size(save) == kPceBatterySize);
    if (optical) {
        const auto path = fs::path(launch.system_directory) / "syscard3.pce";
        auto firmware = DiagnosticPce(true);
        firmware.back() ^= 0x80; // an unused byte in a bank this diagnostic never maps
        PceFixture::Write(path, firmware);
        open(launch);
        boot();
        assert(!session.LoadState(0) && session.Close());
        PceFixture::Write(path, DiagnosticPce(true));
    }
    open(launch);
    boot();
    assert(ram()[kPceSavedAtBoot] == PceSaveValue(optical));
    assert(session.LoadState(0) && ram()[kPceState] == 0x35 && session.Close());
    auto other = launch;
    other.save_directory = (base / "two/saves").string();
    other.settings_directory = (base / "two/settings").string();
    open(other);
    boot();
    assert(ram()[kPceSavedAtBoot] == 0 && backup()[kPceBattery] == 0);
    assert(!session.LoadState(0) && session.Close());
    if (!optical) {
        PceHost archive_host;
        archive_host.probe_api = &api;
        CheckZip(api, archive_host, launch, filename, DiagnosticPce(false));
        assert(archive_host.bank_value == expected_bank_value);
        if (!seven_zip.empty()) {
            archive_host.bank_value = 0;
            Check7z(api, archive_host, launch, seven_zip / (filename + ".7z"));
            assert(archive_host.bank_value == expected_bank_value);
        }
    }
    std::cout << "PASS: " << (supergrafx ? "SuperGrafx " : "PC Engine ") << media.extension().string()
              << (optical ? " guest sector read, CD-DA and firmware-bound states" : " HuCard, RAM mapping and PSG")
              << ", video, I/II/Run, reset, state and isolated BRAM (" << revision << ")\n";
}
} // namespace

int main(int argc, char** argv) {
    if (argc == 3 && std::string_view(argv[1]) == "--write-archive-fixtures") {
        for (const auto* filename : {"diagnostic.pce", "diagnostic.tg16", "diagnostic.sgx"})
            PceFixture::Write(fs::path(argv[2]) / filename, DiagnosticPce(false));
        return 0;
    }
    if (argc == 3 && std::string_view(argv[1]) == "--write-pce-fixtures") {
        WritePceDiagnosticDisc(argv[2]);
        return 0;
    }
    assert(argc >= 4);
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
    fs::path seven_zip, chd;
    for (int i = 4; i < argc; ++i) {
        const fs::path optional(argv[i]);
        if (optional.extension() == ".chd") chd = optional;
        else seven_zip = optional;
    }
    for (const auto* filename : {"diagnostic.pce", "diagnostic.tg16", "diagnostic.sgx"}) {
        const auto folder = base / fs::path(filename).extension().string().substr(1);
        const auto card = folder / filename;
        PceFixture::Write(card, DiagnosticPce(false));
        CheckMedia(api, folder, argv[3], card, false, seven_zip);
    }
    CheckMedia(api, base / "cue", argv[3], WritePceDiagnosticDisc(base / "disc"), true);
    if (!chd.empty()) CheckMedia(api, base / "chd", argv[3], chd, true);
    dlclose(library);
}
