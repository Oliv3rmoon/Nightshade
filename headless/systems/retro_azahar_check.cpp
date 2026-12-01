// SPDX-License-Identifier: GPL-3.0-or-later
#include "catalog.h"
#include "presentation.h"
#include "retro_session.h"

#include <array>
#include <cassert>
#include <cstring>
#include <dlfcn.h>
#include <filesystem>
#include <fstream>
#include <iostream>

namespace fs = std::filesystem;
using namespace Nightshade;

namespace {
void WriteFixture(const fs::path& path) {
    constexpr std::size_t header_size = 0x20, relocation_headers = 3 * 8;
    constexpr std::array<std::uint32_t, 9> code{
        0xe3a00007, // mov r0, #7
        0xe2800023, // add r0, r0, #35
        0xe350002a, // cmp r0, #42
        0x1afffffe, // bne . (exit only after the expected result)
        0xe59f0008, // ldr r0, [pc, #8]
        0xe3a01000, // mov r1, #0
        0xef00000a, // svc #10 (SleepThread)
        0xef000003, // svc #3 (ExitProcess)
        50'000'000, // sleep duration in nanoseconds
    };
    std::array<std::uint8_t, header_size + relocation_headers + code.size() * 4> image{};
    const auto put = [&](std::size_t offset, std::uint32_t value, std::size_t count = 4) {
        for (std::size_t i = 0; i < count; ++i) {
            image[offset + i] = value & 255;
            value >>= 8;
        }
    };
    std::memcpy(image.data(), "3DSX", 4);
    put(4, header_size, 2);
    put(6, 8, 2);
    put(0x10, code.size() * 4);
    for (std::size_t i = 0; i < code.size(); ++i) put(header_size + relocation_headers + i * 4, code[i]);
    std::ofstream output(path, std::ios::binary);
    output.write(reinterpret_cast<const char*>(image.data()), image.size());
    assert(output.good());
}

Retro::Api Bind(void* library) {
    Retro::Api api;
#define BIND(name) api.name = reinterpret_cast<decltype(api.name)>(dlsym(library, "retro_" #name))
    BIND(api_version); BIND(init); BIND(deinit); BIND(set_environment);
    BIND(set_video_refresh); BIND(set_audio_sample); BIND(set_audio_sample_batch);
    BIND(set_input_poll); BIND(set_input_state); BIND(get_system_info);
    BIND(get_system_av_info); BIND(set_controller_port_device); BIND(load_game);
    BIND(unload_game); BIND(run); BIND(reset); BIND(serialize_size);
    BIND(serialize); BIND(unserialize); BIND(get_memory_data); BIND(get_memory_size);
#undef BIND
    return api;
}

struct Presenter final : Retro::Host {
    void Video(const Retro::Frame& frame) override {
        assert(frame.format == RETRO_PIXEL_FORMAT_XRGB8888);
        assert(Retro::ConvertFrame(frame, rgba));
        assert(rgba.size() == std::size_t(frame.width) * frame.height * 4 && rgba[3] == 255);
        ++frames;
    }
    void Audio(std::span<const std::int16_t>, double) override {}
    void PollInput() override { ++polls; }
    std::int16_t Input(unsigned, unsigned, unsigned, unsigned) override { return 0; }
    bool SupportsHardware(const retro_hw_render_callback&) override {
        ++hardware_requests;
        return true;
    }
    std::vector<std::uint8_t> rgba;
    unsigned frames = 0, polls = 0, hardware_requests = 0;
};
} // namespace

int main(int argc, char** argv) {
    assert(argc == 3);
    void* library = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
    if (!library) {
        std::cerr << dlerror() << '\n';
        return 1;
    }
    const auto api = Bind(library);
    assert(api.Complete());
    const auto base = fs::canonical(fs::path(argv[2]).parent_path()) / fs::path(argv[2]).filename();
    const auto media = base / "games", options = base / "settings", saves = base / "saves";
    fs::create_directories(media);
    const auto executable = media / "Lantern Grove.3DSX";
    WriteFixture(executable);
    const auto untouched = saves / "keep.txt";
    fs::create_directories(saves);
    std::ofstream(untouched) << "Keep this profile file";
    const Systems::Root root{Systems::System::n3ds, "test", media.string()};
    Retro::Launch launch{executable.string(), Systems::Key({root.system, root.id, executable.filename().string()}),
        "azahar", "host-software-test", (base / "firmware").string(), saves.string(), {}, options.string(), "test-owner"};
    launch.homebrew3ds_root = root;
    Presenter presenter;
    Retro::Session session(presenter);
    assert(Retro::JoypadPorts("azahar", root.system) == 1);
    assert(session.InspectOptions(api, launch));
    assert(std::distance(fs::directory_iterator(saves), fs::directory_iterator{}) == 1);

    for (unsigned boot = 0; boot < 2; ++boot) {
        presenter.frames = presenter.polls = 0;
        if (!session.Open(api, launch)) {
            std::cerr << session.Error() << '\n';
            return 1;
        }
        assert(session.SaveStatus() == Retro::SaveReadiness::unavailable);
        assert(!session.AllowsSaveStates());
        assert(!session.SaveState(0) && session.Error().find("homebrew adapter") != std::string::npos);
        assert(!session.LoadState(0) && session.Error().find("homebrew adapter") != std::string::npos);
        assert(session.SaveRam());
        for (unsigned frame = 0; frame < 120 && !session.ShutdownRequested(); ++frame) session.Run();
        assert(session.ShutdownRequested() && session.Error().empty());
        assert(presenter.frames >= 2 && presenter.polls >= 2 && presenter.hardware_requests == 0);
        assert(session.Close());
        assert(!fs::exists(base / "firmware"));
        assert(fs::exists(untouched) && std::distance(fs::directory_iterator(saves), fs::directory_iterator{}) == 1);
    }

    const auto malformed = media / "Incomplete.3dsx";
    std::ofstream(malformed, std::ios::binary) << "3DSX";
    auto unsupported = launch;
    unsupported.game_path = malformed.string();
    unsupported.game_key = Systems::Key({root.system, root.id, malformed.filename().string()});
    assert(!session.Open(api, unsupported));
    assert(session.Error().find("could not be read safely") != std::string::npos);
    assert(std::distance(fs::directory_iterator(saves), fs::directory_iterator{}) == 1);
    std::cout << "PASS: Nightshade Session booted and presented original 3DSX homebrew twice\n";
}
