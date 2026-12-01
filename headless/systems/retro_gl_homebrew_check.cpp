// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#include "hardware_gl.h"
#include "homebrew_vita_folder.h"
#include "presentation.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cassert>
#include <chrono>
#include <dlfcn.h>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <optional>
#include <thread>

namespace fs = std::filesystem;
using namespace Nightshade::Retro;

#define RETRO_GL_CHECK_API(X) \
    X(api_version); X(init); X(deinit); X(set_environment); \
    X(set_video_refresh); X(set_audio_sample); X(set_audio_sample_batch); \
    X(set_input_poll); X(set_input_state); X(get_system_info); \
    X(get_system_av_info); X(set_controller_port_device); X(load_game); \
    X(unload_game); X(run); X(reset); X(serialize_size); \
    X(serialize); X(unserialize); X(get_memory_data); X(get_memory_size)

#ifdef NIGHTSHADE_CHECK_VITA_STATIC
extern "C" {
#define DECLARE(name) decltype(retro_##name) vita3k_retro_##name
RETRO_GL_CHECK_API(DECLARE);
#undef DECLARE
}
#endif

namespace {
struct Diagnostic {
    std::string_view core, revision, key, extension;
    unsigned width, height, button;
    std::array<int, 3> idle_color, pressed_color;
    std::optional<std::array<int, 3>> second_idle_color = {};
};
constexpr Diagnostic vita{"vita3k", "5ca83a84", "nightshade-system:psvita:test:ripple-lights.vpk", ".vpk",
                          960, 544, RETRO_DEVICE_ID_JOYPAD_B, {30, 88, 189}, {239, 184, 32}};
constexpr Diagnostic vita_audio{"vita3k", "5ca83a84", "nightshade-system:psvita:test:pulse-beacon.vpk", ".vpk",
                                960, 544, RETRO_DEVICE_ID_JOYPAD_B, {59, 99, 197}, {237, 215, 99}};
constexpr Diagnostic vita_touch{"vita3k", "5ca83a84", "nightshade-system:psvita:test:touch-constellation.vpk", ".vpk",
                                960, 544, RETRO_DEVICE_ID_JOYPAD_L2, {34, 113, 169}, {232, 191, 61}};
constexpr std::array vita_touch_rear_color{218, 78, 166};
constexpr Diagnostic wiiu{"cemu", "58c6bf77", "nightshade-system:wiiu:test:prism-crossing.rpx", ".rpx",
                          1280, 720, RETRO_DEVICE_ID_JOYPAD_A, {35, 108, 210}, {244, 153, 50}};
constexpr Diagnostic gamecube{"dolphin", "09b3ef04d0", "nightshade-system:gamecube:test:lumen-ferry.dol", ".dol",
                              640, 528, RETRO_DEVICE_ID_JOYPAD_A, {254, 0, 0}, {0, 128, 1},
                              std::array{254, 254, 254}};
constexpr Diagnostic wii{"dolphin", "09b3ef04d0", "nightshade-system:wii:test:cloud-marker.dol", ".dol",
                         640, 528, RETRO_DEVICE_ID_JOYPAD_A, {0, 0, 255}, {0, 128, 1},
                         std::array{254, 0, 0}};
struct TestHost final : Host {
    explicit TestHost(const Diagnostic& fixture) : fixture(fixture) {}
    const Diagnostic& fixture;
    HardwareGL graphics;
    bool button_pressed = false;
    bool booted_expected_dolphin_mode = false;
    std::atomic<bool> ran_vita_interpreter = false;
    unsigned frames = 0, polls = 0, idle = 0, pressed = 0, released = 0, rear_touch = 0;
    unsigned audio_frames = 0;
    bool audio_contiguous = true;

    void Video(const Frame& frame) override { assert(!frame.pixels); }
    void Audio(std::span<const std::int16_t> samples, double sample_rate) override {
        if (&fixture != &vita_audio) return;
        assert(sample_rate == 48000 && samples.size() % 2 == 0);
        for (std::size_t i = 0; i < samples.size(); i += 2) {
            const int phase = static_cast<int>(audio_frames++ % 127);
            audio_contiguous &= samples[i] == -6000 + phase * 64 && samples[i + 1] == 6000 - phase * 32;
        }
    }
    void Message(const std::string& text) override {
        if (fixture.core == "dolphin") {
            const auto mode = &fixture == &wii ? "Starting core = Wii mode" : "Starting core = GameCube mode";
            booted_expected_dolphin_mode |= text.find(mode) != std::string::npos;
        }
        if (fixture.core == "vita3k" && text.find("Nightshade Vita CPU bridge executed guest instructions") != text.npos)
            ran_vita_interpreter = true;
        std::cerr << text << '\n';
    }
    void PollInput() override { ++polls; }
    std::int16_t Input(unsigned port, unsigned device, unsigned index, unsigned id) override {
        if (&fixture == &vita_touch) {
            if (port || idle < 2 || rear_touch >= 2) return 0;
            auto pad = ps5::pad::neutral_data();
            pad.connected = 1;
            pad.touch.count = 2;
            pad.touch.points[0] = {0, 0, 0, {}};
            pad.touch.points[1] = {1919, 941, 1, {}};
            if (device == RETRO_DEVICE_POINTER) return VitaPointer(pad, {0, 1920, 942}, index, id);
            if (pressed >= 2) pad.buttons = ps5::pad::kButtonL2;
            if (index || device != RETRO_DEVICE_JOYPAD) return 0;
            const auto buttons = Joypad(pad);
            return id == RETRO_DEVICE_ID_JOYPAD_MASK ? buttons : id < 16 && ((buttons >> id) & 1);
        }
        if (!button_pressed || port || index || device != RETRO_DEVICE_JOYPAD) return 0;
        if (id == RETRO_DEVICE_ID_JOYPAD_MASK) return 1u << fixture.button;
        return id == fixture.button;
    }
    bool SupportsHardware(const retro_hw_render_callback& request) override { return HardwareGL::Supports(request); }
    bool OpenHardware(const retro_hw_render_callback& request, const retro_game_geometry& geometry) override {
        return graphics.Open(request, geometry);
    }
    bool EnterHardware() override { return graphics.Enter(); }
    bool LeaveHardware() override { return graphics.Leave(); }
    void CloseHardware() override { graphics.Close(); }
    std::uintptr_t HardwareFramebuffer() override { return graphics.Framebuffer(); }
    retro_proc_address_t HardwareProcAddress(const char* name) override { return graphics.ProcAddress(name); }
    void HardwareVideo(unsigned width, unsigned height, bool) override {
        assert(width == fixture.width && height == fixture.height);
        ++frames;
        const auto incoming_error = glGetError();
        if (incoming_error != GL_NO_ERROR)
            std::cerr << fixture.core << " GL error before frame readback: " << incoming_error << '\n';
        GLint previous = 0, previous_pack = 0;
        glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &previous);
        glGetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING, &previous_pack);
        glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
        glBindFramebuffer(GL_READ_FRAMEBUFFER, graphics.Framebuffer());
        unsigned idle_pixels = 0, pressed_pixels = 0, rear_pixels = 0;
        const bool split = fixture.second_idle_color.has_value();
        for (const unsigned y : {height / (split ? 4 : 3), split ? height * 3 / 4 : height * 2 / 3}) {
            std::array<unsigned char, 4> pixel{};
            const unsigned x = fixture.core == "vita3k" ? width / 8 : width / 2;
            glReadPixels(x, y, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel.data());
            const auto near = [&](const std::array<int, 3>& color) {
                return std::max({std::abs(pixel[0] - color[0]), std::abs(pixel[1] - color[1]),
                                 std::abs(pixel[2] - color[2])}) < 8;
            };
            const auto& idle_color = fixture.second_idle_color && y > height / 2 ?
                                     *fixture.second_idle_color : fixture.idle_color;
            if (near(idle_color)) ++idle_pixels;
            if (near(fixture.pressed_color)) ++pressed_pixels;
            if (&fixture == &vita_touch && near(vita_touch_rear_color)) ++rear_pixels;
        }
        if (fixture.second_idle_color) {
            idle_pixels = idle_pixels == 2;
            pressed_pixels = pressed_pixels == 2;
        }
        if (&fixture == &vita_touch ? rear_touch : pressed) released += idle_pixels;
        else idle += idle_pixels;
        pressed += pressed_pixels;
        rear_touch += rear_pixels;
        glBindFramebuffer(GL_READ_FRAMEBUFFER, previous);
        glBindBuffer(GL_PIXEL_PACK_BUFFER, previous_pack);
        assert(glGetError() == GL_NO_ERROR);
    }
};

std::string Read(const fs::path& path) {
    std::ifstream file(path, std::ios::binary);
    assert(file);
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}

std::string ReadVitaFolder(const fs::path& path) {
    std::vector<std::uint8_t> bytes;
    assert(Nightshade::Systems::HomebrewVita::FolderPackage(bytes).Write(path));
    return {bytes.begin(), bytes.end()};
}
}

int main(int argc, char** argv) {
    assert(argc == 5 || argc == 6);
    const std::string_view core(argv[4]);
    const bool check_vita_audio = core == "vita3k-audio";
    const bool check_vita_touch = core == "vita3k-touch";
    const bool expect_vita_interpreter = argc == 6;
    assert(!expect_vita_interpreter || ((core == vita.core || check_vita_audio || check_vita_touch) &&
        std::string_view(argv[5]) == "--expect-vita-interpreter"));
    const bool wii_dol = core == "wii";
    const auto& fixture = check_vita_touch ? vita_touch : check_vita_audio ? vita_audio : core == vita.core ? vita :
        core == wiiu.core ? wiiu : wii_dol ? wii : gamecube;
    assert(wii_dol || check_vita_audio || check_vita_touch || fixture.core == core);
    const fs::path base = argv[2], original = fs::absolute(argv[3]);
    using namespace Nightshade::Systems;
    const bool check_vita = fixture.core == vita.core;
    const bool vita_folder = check_vita && fs::is_directory(fs::symlink_status(original));
    const auto read_original = [&] { return vita_folder ? ReadVitaFolder(original) : Read(original); };
    const auto original_bytes = read_original();
    const auto bios = base / "bios";
    const auto saves = base / "saves";
    fs::create_directories(bios);
    fs::create_directories(saves);
    std::ofstream(bios / "untouched") << "firmware sentinel";
    std::ofstream(saves / "untouched") << "save sentinel";
    const bool wiiu_bundle = fixture.core == "cemu" && original.extension() == ".wuhb";
    const auto malformed = base / ("broken" + std::string(wiiu_bundle ? ".wuhb" : fixture.extension));
    std::ofstream(malformed, std::ios::binary) << original_bytes.substr(0, 20);

    const auto display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    assert(eglInitialize(display, nullptr, nullptr) && eglBindAPI(EGL_OPENGL_API));
    const EGLint config_attrs[]{EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_BIT,
        EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8, EGL_NONE};
    EGLConfig config{};
    EGLint count = 0;
    assert(eglChooseConfig(display, config_attrs, &config, 1, &count) && count == 1);
    const EGLint surface_attrs[]{EGL_WIDTH, static_cast<EGLint>(fixture.width), EGL_HEIGHT,
                                 static_cast<EGLint>(fixture.height), EGL_NONE};
    const EGLint context_attrs[]{EGL_CONTEXT_MAJOR_VERSION_KHR, 4, EGL_CONTEXT_MINOR_VERSION_KHR, 5,
        EGL_CONTEXT_OPENGL_PROFILE_MASK_KHR, EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT_KHR, EGL_NONE};
    const auto surface = eglCreatePbufferSurface(display, config, surface_attrs);
    const auto frontend = eglCreateContext(display, config, EGL_NO_CONTEXT, context_attrs);
    assert(surface != EGL_NO_SURFACE && frontend != EGL_NO_CONTEXT);
    assert(eglMakeCurrent(display, surface, surface, frontend));
    glViewport(11, 13, 201, 207);
    glEnable(GL_SCISSOR_TEST);
    const auto check_frontend = [&] {
        assert(eglGetCurrentContext() == frontend);
        std::array<GLint, 4> viewport{};
        glGetIntegerv(GL_VIEWPORT, viewport.data());
        assert((viewport == std::array<GLint, 4>{11, 13, 201, 207}));
        assert(glIsEnabled(GL_SCISSOR_TEST) && glGetError() == GL_NO_ERROR);
    };
    Api api{};
#ifdef NIGHTSHADE_CHECK_VITA_STATIC
    assert(expect_vita_interpreter);
#define BIND(name) api.name = &vita3k_retro_##name
#else
    void* library = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
    if (!library) { std::cerr << dlerror() << '\n'; return 1; }
#define BIND(name) api.name = reinterpret_cast<decltype(api.name)>(dlsym(library, "retro_" #name)); assert(api.name)
#endif
    RETRO_GL_CHECK_API(BIND);
#undef BIND
#undef RETRO_GL_CHECK_API

    std::string key = wiiu_bundle ? "nightshade-system:wiiu:test:prism-crossing.wuhb" : std::string(fixture.key);
    auto launch_path = original.string();
    std::vector<Root> roots;
    if (check_vita) {
        roots.push_back({System::psvita, "test", original.parent_path().string()});
        key = Key({System::psvita, "test", original.filename().string()});
        const auto scan = Scan(roots);
        const auto selected = std::find_if(scan.games.begin(), scan.games.end(),
            [&](const auto& game) { return game.key == key; });
        assert(selected != scan.games.end());
        const auto resolved = Resolve(selected->key, roots);
        assert(resolved && resolved->path == selected->path && resolved->folder == vita_folder);
        const auto title = check_vita_touch ? "Touch Constellation" : check_vita_audio ? "Pulse Beacon" : "Ripple Lights";
        assert(resolved->name == title);
        assert(resolved->format == (vita_folder ? "Folder" : "VPK"));
        assert(!Resolve(Key({System::psp, "test", original.filename().string()}), roots));
        launch_path = resolved->path;
    }
    Launch launch{launch_path, key, std::string(fixture.core),
                  std::string(fixture.revision), bios.string(), saves.string(), {}};
    if (expect_vita_interpreter)
        launch.options.emplace("vita3k_memory_mapping", "disabled");
    TestHost host(fixture);
    Session session(host);
    auto invalid = launch;
    invalid.game_path = malformed.string();
    assert(!session.Open(api, invalid));
    if (fixture.core == gamecube.core) {
        invalid = launch;
        invalid.game_key = wii_dol ? "nightshade-system:gamecube:test:cloud-marker.dol" :
                                      "nightshade-system:wii:test:lumen-ferry.dol";
        assert(!session.Open(api, invalid));
        invalid = launch;
        const auto disc = base / (wii_dol ? "cloud-marker.iso" : "lumen-ferry.iso");
        std::ofstream(disc, std::ios::binary) << original_bytes;
        invalid.game_path = disc.string();
        invalid.game_key = wii_dol ? "nightshade-system:wii:test:cloud-marker.iso" :
                                      "nightshade-system:gamecube:test:lumen-ferry.iso";
        assert(!session.Open(api, invalid));
    }
    assert(!session.OpenForContinue(api, launch));
    assert(!session.InspectSnapshotIdentity(api, launch));
    assert(std::distance(fs::directory_iterator(saves), fs::directory_iterator()) == 1);
    check_frontend();
    if (!session.Open(api, launch)) { std::cerr << session.Error() << '\n'; return 1; }
    assert(!session.AllowsSaveStates() && session.SaveStatus() == SaveReadiness::unavailable);
    assert(session.AV().geometry.base_width == fixture.width && session.AV().geometry.base_height == fixture.height);
    check_frontend();
    // Dolphin sends duplicate frames until the display changes. One frame with
    // both expected color bands is enough to activate or release the controller.
    const unsigned observations = fixture.second_idle_color ? 1 : 2;
    const unsigned max_frames = wii_dol ? 600 : 240;
    const unsigned required_audio = check_vita_audio ? 4096 : 0;
    for (unsigned tick = 0; tick < max_frames && (!host.released || host.audio_frames < required_audio); ++tick) {
        host.button_pressed = host.idle >= observations && host.pressed < observations;
        assert(session.Run());
        check_frontend();
        std::this_thread::sleep_for(std::chrono::milliseconds(12));
    }
    std::cerr << core << " hardware frames=" << host.frames << " idle=" << host.idle << " pressed=" << host.pressed
              << " released=" << host.released << " polls=" << host.polls << '\n';
    assert(host.idle >= observations && host.pressed >= observations && host.released && host.polls);
    if (check_vita_audio) {
        std::cerr << core << " audio frames=" << host.audio_frames << " contiguous=" << host.audio_contiguous << '\n';
        assert(host.audio_frames >= required_audio && host.audio_contiguous);
    }
    if (check_vita_touch) {
        std::cerr << core << " both front and rear endpoints matched, rear observations=" << host.rear_touch << '\n';
        assert(host.rear_touch >= observations);
    }
    if (fixture.core == "dolphin") assert(host.booted_expected_dolphin_mode);
    if (expect_vita_interpreter) {
        if (!host.ran_vita_interpreter) {
            std::cerr << "The Vita core did not report executing guest instructions through the Nightshade bridge.\n";
            return 1;
        }
        std::cout << "PASS: the Nightshade Vita CPU bridge ran inside the libretro session.\n";
    }
    assert(session.SaveRamForExit());
    assert(session.Close());
    check_frontend();
    assert(!host.graphics.Texture());
    assert(std::distance(fs::directory_iterator(saves), fs::directory_iterator()) == 1);
    assert(std::distance(fs::directory_iterator(bios), fs::directory_iterator()) == 1);
    assert(Read(saves / "untouched") == "save sentinel" && Read(bios / "untouched") == "firmware sentinel");
    assert(session.Open(api, launch));
    check_frontend();
    assert(session.Close());
    check_frontend();
    assert(!host.graphics.Texture());
    assert(std::distance(fs::directory_iterator(saves), fs::directory_iterator()) == 1);
    assert(read_original() == original_bytes);
    if (check_vita) {
        const auto returned = Resolve(key, roots);
        assert(returned && returned->path == launch.game_path && returned->folder == vita_folder);
        std::cout << "PASS: Vita Library selected and returned to " << returned->name << " ("
                  << returned->format << ") using " << key << ".\n";
    }

#ifndef NIGHTSHADE_CHECK_VITA_STATIC
    dlclose(library);
#endif
    eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    eglDestroyContext(display, frontend);
    eglDestroySurface(display, surface);
    eglTerminate(display);
    std::cout << "PASS: " << core << " diagnostic boot, mapped input, scoped storage, and frontend GL isolation.\n";
}
