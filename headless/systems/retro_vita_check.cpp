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
struct VitaHost final : Host {
    HardwareGL graphics;
    bool cross = false;
    unsigned frames = 0, polls = 0, idle = 0, pressed = 0, released = 0;

    void Video(const Frame& frame) override { assert(!frame.pixels); }
    void Audio(std::span<const std::int16_t>, double) override {}
    void Message(const std::string& text) override { std::cerr << text << '\n'; }
    void PollInput() override { ++polls; }
    std::int16_t Input(unsigned port, unsigned device, unsigned index, unsigned id) override {
        if (!cross || port || index || device != RETRO_DEVICE_JOYPAD) return 0;
        if (id == RETRO_DEVICE_ID_JOYPAD_MASK) return 1u << RETRO_DEVICE_ID_JOYPAD_B;
        return id == RETRO_DEVICE_ID_JOYPAD_B;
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
        assert(width == 960 && height == 544);
        ++frames;
        GLint previous = 0;
        glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &previous);
        glBindFramebuffer(GL_READ_FRAMEBUFFER, graphics.Framebuffer());
        for (int y : {120, 420}) {
            std::array<unsigned char, 4> pixel{};
            glReadPixels(120, y, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel.data());
            const auto near = [&](int r, int g, int b) {
                return std::max({std::abs(pixel[0] - r), std::abs(pixel[1] - g), std::abs(pixel[2] - b)}) < 8;
            };
            if (near(30, 88, 189)) {
                if (pressed) ++released;
                else ++idle;
            }
            if (near(239, 184, 32)) ++pressed;
        }
        glBindFramebuffer(GL_READ_FRAMEBUFFER, previous);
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
    assert(argc == 4);
    const fs::path base = argv[2], original = argv[3];
    const auto original_bytes = Read(original);
    const auto bios = base / "bios";
    const auto saves = base / "saves";
    fs::create_directories(bios);
    fs::create_directories(saves);
    std::ofstream(bios / "untouched") << "firmware sentinel";
    std::ofstream(saves / "untouched") << "save sentinel";
    const auto malformed = base / "broken.vpk";
    std::ofstream(malformed, std::ios::binary) << original_bytes.substr(0, 20);

    const auto display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    assert(eglInitialize(display, nullptr, nullptr) && eglBindAPI(EGL_OPENGL_API));
    const EGLint config_attrs[]{EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_BIT,
        EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8, EGL_NONE};
    EGLConfig config{};
    EGLint count = 0;
    assert(eglChooseConfig(display, config_attrs, &config, 1, &count) && count == 1);
    const EGLint surface_attrs[]{EGL_WIDTH, 960, EGL_HEIGHT, 544, EGL_NONE};
    const EGLint context_attrs[]{EGL_CONTEXT_MAJOR_VERSION_KHR, 4, EGL_CONTEXT_MINOR_VERSION_KHR, 4,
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

    Launch launch{original.string(), "nightshade-system:psvita:test:ripple-lights.vpk", "vita3k",
                  "5ca83a84", bios.string(), saves.string(), {}};
    VitaHost host;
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
    assert(session.AV().geometry.base_width == 960 && session.AV().geometry.base_height == 544);
    check_frontend();
    for (unsigned tick = 0; tick < 240 && !host.released; ++tick) {
        host.cross = host.idle >= 2 && host.pressed < 2;
        assert(session.Run());
        check_frontend();
        std::this_thread::sleep_for(std::chrono::milliseconds(12));
    }
    std::cout << "Vita hardware frames=" << host.frames << " idle=" << host.idle << " pressed=" << host.pressed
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
    std::cout << "PASS: Vita diagnostic boot, mapped Cross, scoped storage, and frontend GL isolation.\n";
}
