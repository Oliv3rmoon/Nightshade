// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#include "hardware_gl.h"
#include "retro_session.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <chrono>
#include <dlfcn.h>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <thread>

namespace fs = std::filesystem;
using namespace Nightshade::Retro;

namespace {
struct Diagnostic {
    std::string_view core, revision, key, extension;
    unsigned width, height, button;
    std::array<int, 3> idle_color, pressed_color;
};
constexpr Diagnostic vita{"vita3k", "5ca83a84", "nightshade-system:psvita:test:ripple-lights.vpk", ".vpk",
                          960, 544, RETRO_DEVICE_ID_JOYPAD_B, {30, 88, 189}, {239, 184, 32}};
constexpr Diagnostic wiiu{"cemu", "58c6bf77", "nightshade-system:wiiu:test:prism-crossing.rpx", ".rpx",
                          1280, 720, RETRO_DEVICE_ID_JOYPAD_A, {35, 108, 210}, {244, 153, 50}};
struct TestHost final : Host {
    explicit TestHost(const Diagnostic& fixture) : fixture(fixture) {}
    const Diagnostic& fixture;
    HardwareGL graphics;
    bool button_pressed = false;
    unsigned frames = 0, polls = 0, idle = 0, pressed = 0, released = 0;

    void Video(const Frame& frame) override { assert(!frame.pixels); }
    void Audio(std::span<const std::int16_t>, double) override {}
    void Message(const std::string& text) override { std::cerr << text << '\n'; }
    void PollInput() override { ++polls; }
    std::int16_t Input(unsigned port, unsigned device, unsigned index, unsigned id) override {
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
        for (unsigned y : {height / 3, height * 2 / 3}) {
            std::array<unsigned char, 4> pixel{};
            const unsigned x = fixture.core == "vita3k" ? width / 8 : width / 2;
            glReadPixels(x, y, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel.data());
            const auto near = [&](const std::array<int, 3>& color) {
                return std::max({std::abs(pixel[0] - color[0]), std::abs(pixel[1] - color[1]),
                                 std::abs(pixel[2] - color[2])}) < 8;
            };
            if (near(fixture.idle_color)) {
                if (pressed) ++released;
                else ++idle;
            }
            if (near(fixture.pressed_color)) ++pressed;
        }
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
}

int main(int argc, char** argv) {
    assert(argc == 5);
    const auto& fixture = std::string_view(argv[4]) == vita.core ? vita : wiiu;
    assert(fixture.core == argv[4]);
    const fs::path base = argv[2], original = argv[3];
    const auto original_bytes = Read(original);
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
    void* library = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
    if (!library) { std::cerr << dlerror() << '\n'; return 1; }
    Api api{};
#define BIND(name) api.name = reinterpret_cast<decltype(api.name)>(dlsym(library, "retro_" #name)); assert(api.name)
    BIND(api_version); BIND(init); BIND(deinit); BIND(set_environment); BIND(set_video_refresh);
    BIND(set_audio_sample); BIND(set_audio_sample_batch); BIND(set_input_poll); BIND(set_input_state);
    BIND(get_system_info); BIND(get_system_av_info); BIND(set_controller_port_device);
    BIND(load_game); BIND(unload_game); BIND(run); BIND(reset); BIND(serialize_size);
    BIND(serialize); BIND(unserialize); BIND(get_memory_data); BIND(get_memory_size);
#undef BIND

    const std::string key = wiiu_bundle ? "nightshade-system:wiiu:test:prism-crossing.wuhb" : std::string(fixture.key);
    Launch launch{original.string(), key, std::string(fixture.core),
                  std::string(fixture.revision), bios.string(), saves.string(), {}};
    TestHost host(fixture);
    Session session(host);
    auto invalid = launch;
    invalid.game_path = malformed.string();
    assert(!session.Open(api, invalid));
    assert(!session.OpenForContinue(api, launch));
    assert(!session.InspectSnapshotIdentity(api, launch));
    assert(std::distance(fs::directory_iterator(saves), fs::directory_iterator()) == 1);
    check_frontend();
    if (!session.Open(api, launch)) { std::cerr << session.Error() << '\n'; return 1; }
    assert(!session.AllowsSaveStates() && session.SaveStatus() == SaveReadiness::unavailable);
    assert(session.AV().geometry.base_width == fixture.width && session.AV().geometry.base_height == fixture.height);
    check_frontend();
    for (unsigned tick = 0; tick < 240 && !host.released; ++tick) {
        host.button_pressed = host.idle >= 2 && host.pressed < 2;
        assert(session.Run());
        check_frontend();
        std::this_thread::sleep_for(std::chrono::milliseconds(12));
    }
    std::cout << fixture.core << " hardware frames=" << host.frames << " idle=" << host.idle << " pressed=" << host.pressed
              << " released=" << host.released << " polls=" << host.polls << '\n';
    assert(host.idle >= 2 && host.pressed >= 2 && host.released && host.polls);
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
    assert(Read(original) == original_bytes);

    dlclose(library);
    eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    eglDestroyContext(display, frontend);
    eglDestroySurface(display, surface);
    eglTerminate(display);
    std::cout << "PASS: " << fixture.core << " diagnostic boot, mapped input, scoped storage, and frontend GL isolation.\n";
}
