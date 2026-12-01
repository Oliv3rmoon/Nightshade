// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#include "diagnostic_neogeo.h"
#include "retro_archive_check.h"
#include "retro_inspect_check.h"
#include <array>
#include <cassert>
#include <cstring>
#include <dlfcn.h>

using namespace Nightshade::Retro;
using namespace Nightshade::Retro::Test;
namespace fs = std::filesystem;

namespace {
constexpr std::size_t kAesCardSize = 0x800, kCardMarker = 0x180;
constexpr auto kNeoGeoA = static_cast<std::uint16_t>(1u << RETRO_DEVICE_ID_JOYPAD_B);

bool Red(std::uint32_t pixel) {
    return ((pixel >> 16) & 255) > 140 && ((pixel >> 8) & 255) < 100 && (pixel & 255) < 100;
}
bool Green(std::uint32_t pixel) {
    return ((pixel >> 16) & 255) < 100 && ((pixel >> 8) & 255) > 140 && (pixel & 255) < 100;
}
bool Blue(std::uint32_t pixel) {
    return ((pixel >> 16) & 255) < 100 && ((pixel >> 8) & 255) < 100 && (pixel & 255) > 140;
}
bool Yellow(std::uint32_t pixel) {
    return ((pixel >> 16) & 255) > 140 && ((pixel >> 8) & 255) > 140 && (pixel & 255) < 100;
}

struct NeoGeoHost final : Host {
    std::array<std::uint16_t, 2> buttons{};
    unsigned frames = 0;
    std::uint32_t left = 0, right = 0;
    bool saw_idle_panels = false;

    void Video(const Frame& frame) override {
        if (!frame.pixels) return;
        assert(frame.format == RETRO_PIXEL_FORMAT_XRGB8888 && frame.width >= 256 && frame.height >= 192);
        assert(frame.pitch >= frame.width * sizeof(left));
        const auto* middle = static_cast<const std::uint8_t*>(frame.pixels) + frame.height / 2 * frame.pitch;
        std::memcpy(&left, middle + frame.width / 4 * sizeof(left), sizeof(left));
        std::memcpy(&right, middle + frame.width * 3 / 4 * sizeof(right), sizeof(right));
        saw_idle_panels |= Red(left) && Blue(right);
        ++frames;
    }
    void Audio(std::span<const std::int16_t>, double) override {}
    void PollInput() override {}
    std::int16_t Input(unsigned port, unsigned device, unsigned index, unsigned id) override {
        if (port >= buttons.size() || device != RETRO_DEVICE_JOYPAD || index) return 0;
        if (id == RETRO_DEVICE_ID_JOYPAD_MASK) return static_cast<std::int16_t>(buttons[port]);
        return id < 16 && (buttons[port] & (1u << id));
    }
    void Message(const std::string& text) override { std::cerr << text << '\n'; }
};

void Run(Session& session, unsigned frames) {
    for (unsigned i = 0; i < frames; ++i) assert(session.Run());
}

void Open(Session& session, const Api& api, const Launch& launch) {
    const bool opened = session.Open(api, launch);
    if (!opened) std::cerr << launch.game_path << ": " << session.Error() << '\n';
    assert(opened);
}

void CheckAes(const Api& api, const fs::path& directory, const std::string& revision, const fs::path& seven_zip) {
    const auto cart = WriteNeoGeoCartridge(directory / "games");
    const Launch launch{cart.string(), "nightshade-system:neogeo:test:" + cart.filename().string(),
        "geolith", revision, (directory / "bios").string(), (directory / "owner/saves").string(),
        {}, (directory / "owner/settings").string()};
    CheckInspection(api, launch);
    {
        NeoGeoHost host;
        Session session(host);
        auto missing_bios = launch;
        missing_bios.save_directory = (directory / "missing-bios/saves").string();
        assert(!session.Open(api, missing_bios));
        assert(session.Error().find("aes.zip") != std::string::npos);
        assert(!fs::exists(missing_bios.save_directory) || fs::is_empty(missing_bios.save_directory));
        const auto bios = WriteNeoGeoAesBios(launch.system_directory);
        assert(fs::is_regular_file(bios));

        const auto memory = [&](unsigned id, std::size_t size) {
            auto* data = static_cast<std::uint8_t*>(api.get_memory_data(id));
            const auto actual = api.get_memory_size(id);
            if (!data || actual != size) std::cerr << "Unexpected Neo Geo memory size for region " << id << ": " << actual << '\n';
            assert(data && actual == size);
            return data;
        };
        const auto ram = [&] { return memory(RETRO_MEMORY_SYSTEM_RAM, kNeoGeoWorkRamSize); };
        const auto work = [&](std::size_t address) { return NeoGeoWorkWord(ram(), address); };
        const auto card = [&] { return memory(RETRO_MEMORY_SAVE_RAM, kAesCardSize); };
        const auto pads = [&](std::uint16_t p1, std::uint16_t p2) {
            assert(work(kNeoGeoPad1) == p1 && work(kNeoGeoPad2) == p2);
        };
        const auto startup = [&] {
            const auto previous_frames = host.frames;
            Run(session, 16);
            if (work(kNeoGeoMarker) != kNeoGeoMarkerFirst || !Red(host.left) || !Blue(host.right)) {
                std::cerr << "Tile Beacon after startup: marker 0x" << std::hex << work(kNeoGeoMarker)
                          << ", left 0x" << host.left << ", right 0x" << host.right << std::dec << '\n';
            }
            assert(work(kNeoGeoMarker) == kNeoGeoMarkerFirst && work(kNeoGeoMarker + 2) == kNeoGeoMarkerSecond);
            assert(host.frames > previous_frames && Red(host.left) && Blue(host.right));
            pads(kNeoGeoPadReleased, kNeoGeoPadReleased);
        };

        Open(session, api, launch);
        startup();
        host.buttons[1] = kNeoGeoA;
        Run(session, 5);
        pads(kNeoGeoPadReleased, kNeoGeoPadPressed);
        assert(Red(host.left) && Yellow(host.right));
        host.buttons[0] = kNeoGeoA;
        host.buttons[1] = 0;
        Run(session, 5);
        pads(kNeoGeoPadPressed, kNeoGeoPadReleased);
        assert(Green(host.left) && Blue(host.right));
        host.buttons[1] = kNeoGeoA;
        Run(session, 5);
        pads(kNeoGeoPadPressed, kNeoGeoPadPressed);
        assert(Green(host.left) && Yellow(host.right));
        host.buttons = {};
        Run(session, 5);
        pads(kNeoGeoPadReleased, kNeoGeoPadReleased);
        assert(Red(host.left) && Blue(host.right));

        const auto fresh = card()[kCardMarker];
        const auto saved = static_cast<std::uint8_t>(fresh ^ 0x5a);
        card()[kCardMarker] = saved;
        assert(session.SaveRam());
        SetNeoGeoWorkWord(ram(), kNeoGeoState, 0x3542);
        assert(session.SaveState(0));
        SetNeoGeoWorkWord(ram(), kNeoGeoState, 0x9584);
        assert(session.LoadState(0) && work(kNeoGeoState) == 0x3542);
        api.reset();
        startup();
        assert(work(kNeoGeoState) == 0 && card()[kCardMarker] == saved);

        const std::string owner_base = session.SaveBase();
        const fs::path owner_card = owner_base + ".srm";
        assert(fs::is_regular_file(owner_base + ".state0"));
        assert(session.Close() && fs::file_size(owner_card) == kAesCardSize);

        assert(WriteNeoGeoAesBios(launch.system_directory, 0x5a) == bios);
        Open(session, api, launch);
        startup();
        assert(session.SaveBase() == owner_base && card()[kCardMarker] == saved);
        assert(!session.LoadState(0));
        assert(session.Error() == "This save state belongs to another game or emulator version.");
        assert(work(kNeoGeoState) == 0 && session.Close());

        assert(WriteNeoGeoAesBios(launch.system_directory) == bios);
        Open(session, api, launch);
        startup();
        assert(session.SaveBase() == owner_base && card()[kCardMarker] == saved);
        assert(session.LoadState(0) && work(kNeoGeoState) == 0x3542 && session.Close());

        auto other = launch;
        other.save_directory = (directory / "other/saves").string();
        other.settings_directory = (directory / "other/settings").string();
        Open(session, api, other);
        startup();
        assert(card()[kCardMarker] == fresh && !session.LoadState(0) && session.Close());
        std::ifstream bytes(owner_card, std::ios::binary);
        bytes.seekg(kCardMarker);
        assert(bytes.get() == saved);
    }

    NeoGeoHost archived;
    CheckZip(api, archived, launch, cart.filename().string(), DiagnosticNeoGeo());
    assert(archived.saw_idle_panels);
    if (!seven_zip.empty()) {
        archived.saw_idle_panels = false;
        Check7z(api, archived, launch, seven_zip / (cart.filename().string() + ".7z"));
        assert(archived.saw_idle_panels);
    }
    std::cout << "PASS: Neo Geo AES, XRGB8888 and independent pads, reset, firmware-bound states, and isolated card persistence ("
              << revision << ")\n";
}
} // namespace

int main(int argc, char** argv) {
    if (argc == 3 && std::string_view(argv[1]) == "--write-archive-fixtures") {
        WriteNeoGeoCartridge(argv[2]);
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
    CheckAes(api, argv[2], argv[3], argc == 5 ? fs::path(argv[4]) : fs::path{});
    dlclose(library);
}
