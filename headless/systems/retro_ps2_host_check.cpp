// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#include "retro_session.h"

#ifndef GL_SILENCE_DEPRECATION
#define GL_SILENCE_DEPRECATION
#endif
#include <OpenGL/OpenGL.h>
#include <OpenGL/gl3.h>

#include <array>
#include <cmath>
#include <dlfcn.h>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>

namespace fs = std::filesystem;
using namespace Nightshade::Retro;

namespace {
void Require(bool condition, std::string_view message) {
    if (!condition) throw std::runtime_error(std::string(message));
}

struct Context {
    CGLContextObj current = nullptr, previous = nullptr;

    bool Open() {
        previous = CGLGetCurrentContext();
        const CGLPixelFormatAttribute attributes[]{kCGLPFAOpenGLProfile,
            static_cast<CGLPixelFormatAttribute>(kCGLOGLPVersion_3_2_Core),
            kCGLPFAAccelerated, kCGLPFAAllowOfflineRenderers, static_cast<CGLPixelFormatAttribute>(0)};
        CGLPixelFormatObj format = nullptr;
        GLint count = 0;
        const auto selected = CGLChoosePixelFormat(attributes, &format, &count);
        const bool created = selected == kCGLNoError && count > 0 && format &&
                             CGLCreateContext(format, nullptr, &current) == kCGLNoError;
        if (format) CGLReleasePixelFormat(format);
        return created && Enter();
    }

    bool Enter() const { return current && CGLSetCurrentContext(current) == kCGLNoError; }
    bool Restore() const { return CGLSetCurrentContext(previous) == kCGLNoError; }
    void Close() {
        if (!current) return;
        if (CGLGetCurrentContext() == current) Restore();
        CGLReleaseContext(current);
        current = previous = nullptr;
    }
    ~Context() { Close(); }
};

enum class Image { unknown, idle, pressed };
struct TestHost final : Host {
    Context game;
    GLuint framebuffer = 0, texture = 0, depth = 0;
    unsigned frames = 0, polls = 0;
    bool cross = false;
    Image image = Image::unknown;

    void Video(const Frame& frame) override { Require(!frame.pixels, "Expected hardware video"); }
    void Audio(std::span<const std::int16_t>, double) override {}
    void Message(const std::string& text) override { std::cerr << text << '\n'; }
    void PollInput() override { ++polls; }
    std::int16_t Input(unsigned port, unsigned device, unsigned index, unsigned id) override {
        if (!cross || port || index || device != RETRO_DEVICE_JOYPAD) return 0;
        if (id == RETRO_DEVICE_ID_JOYPAD_MASK) return 1u << RETRO_DEVICE_ID_JOYPAD_B;
        return id == RETRO_DEVICE_ID_JOYPAD_B;
    }

    bool SupportsHardware(const retro_hw_render_callback& request) override {
        return request.context_type == RETRO_HW_CONTEXT_OPENGL_CORE && request.context_reset &&
               request.version_major == 3 && request.version_minor == 2 && !request.debug_context;
    }

    bool OpenHardware(const retro_hw_render_callback& request, const retro_game_geometry& geometry) override {
        constexpr GLsizei target_size = 1024;
        if (game.current || !SupportsHardware(request) || geometry.base_width != 640 ||
            geometry.base_height != 448 || geometry.max_width > target_size || geometry.max_height > target_size ||
            !game.Open()) return false;

        glGenFramebuffers(1, &framebuffer);
        glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
        glGenTextures(1, &texture);
        glBindTexture(GL_TEXTURE_2D, texture);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, target_size, target_size, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture, 0);
        glGenRenderbuffers(1, &depth);
        glBindRenderbuffer(GL_RENDERBUFFER, depth);
        glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, target_size, target_size);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, depth);
        return framebuffer && texture && depth && glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE &&
               glGetError() == GL_NO_ERROR;
    }

    bool EnterHardware() override { return game.Enter(); }
    bool LeaveHardware() override { return game.Restore(); }
    void CloseHardware() override {
        if (game.Enter()) {
            glDeleteRenderbuffers(1, &depth);
            glDeleteFramebuffers(1, &framebuffer);
            glDeleteTextures(1, &texture);
        }
        framebuffer = texture = depth = 0;
        game.Close();
    }
    std::uintptr_t HardwareFramebuffer() override { return framebuffer; }
    retro_proc_address_t HardwareProcAddress(const char* name) override {
        return reinterpret_cast<retro_proc_address_t>(dlsym(RTLD_DEFAULT, name));
    }

    void HardwareVideo(unsigned width, unsigned height, bool) override {
        Require(width == 640 && height == 448, "Unexpected PS2 video dimensions");
        Require(CGLGetCurrentContext() == game.current, "PS2 video ran outside its own context");
        ++frames;
        GLint previous_fbo = 0, previous_pack = 0;
        glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &previous_fbo);
        glGetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING, &previous_pack);
        glBindFramebuffer(GL_READ_FRAMEBUFFER, framebuffer);
        glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
        std::array<std::array<unsigned char, 4>, 2> pixels{};
        glReadPixels(width / 2, height / 3, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixels[0].data());
        glReadPixels(width / 2, height * 2 / 3, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixels[1].data());
        glBindBuffer(GL_PIXEL_PACK_BUFFER, static_cast<GLuint>(previous_pack));
        glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(previous_fbo));
        Require(glGetError() == GL_NO_ERROR, "Could not read the PS2 framebuffer");

        const auto matches = [&](int r, int g, int b) {
            for (const auto& pixel : pixels) {
                if (std::abs(pixel[0] - r) > 8 || std::abs(pixel[1] - g) > 8 || std::abs(pixel[2] - b) > 8)
                    return false;
            }
            return true;
        };
        image = matches(29, 114, 172) ? Image::idle : matches(32, 204, 109) ? Image::pressed : Image::unknown;
    }
};

std::string Read(const fs::path& path) {
    std::ifstream input(path, std::ios::binary);
    Require(static_cast<bool>(input), "Could not read fixture or sentinel");
    return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
}

struct Library {
    explicit Library(const char* path) : handle(dlopen(path, RTLD_NOW | RTLD_LOCAL)) {
        if (!handle) throw std::runtime_error(dlerror());
    }
    ~Library() { dlclose(handle); }
    void* handle;
};

Api Bind(const Library& library) {
    Api api{};
#define BIND(name) api.name = reinterpret_cast<decltype(api.name)>(dlsym(library.handle, "retro_" #name)); \
    Require(api.name, "Missing retro_" #name)
    BIND(api_version); BIND(init); BIND(deinit); BIND(set_environment); BIND(set_video_refresh);
    BIND(set_audio_sample); BIND(set_audio_sample_batch); BIND(set_input_poll); BIND(set_input_state);
    BIND(get_system_info); BIND(get_system_av_info); BIND(set_controller_port_device);
    BIND(load_game); BIND(unload_game); BIND(run); BIND(reset); BIND(serialize_size);
    BIND(serialize); BIND(unserialize); BIND(get_memory_data); BIND(get_memory_size);
#undef BIND
    return api;
}
} // namespace

int main(int argc, char** argv) try {
    Require(argc == 4, "Usage: retro_ps2_host_check <core> <temp-directory> <original-elf>");
    const fs::path base = argv[2], original = argv[3];
    const auto bytes = Read(original);
    Require(original.extension() == ".elf" && bytes.size() > 52, "Expected the original Harbor Lights ELF");
    Require(fs::is_directory(base), "Expected a disposable test directory");
    const auto bios = base / "bios", saves = base / "saves", settings = base / "settings";
    for (const auto& directory : {bios, saves, settings})
        Require(fs::create_directory(directory), "Expected fresh BIOS, save and settings directories");
    std::ofstream(saves / "untouched") << "save sentinel";
    const auto broken = base / "truncated.elf", misleading = base / "harbor-lights.iso";
    std::ofstream(broken, std::ios::binary) << bytes.substr(0, 20);
    std::ofstream(misleading, std::ios::binary) << bytes;

    Library library(argv[1]);
    const Api api = Bind(library);
    retro_system_info info{};
    api.get_system_info(&info);
    Require(info.library_name && std::string_view(info.library_name) == "Play!" && info.library_version &&
            std::string_view(info.library_version).find("1f27232") != std::string_view::npos,
            "Expected the pinned Play! test core");
    Context frontend;
    Require(frontend.Open(), "Could not create the caller's CGL context");
    glViewport(11, 13, 201, 207);
    glEnable(GL_SCISSOR_TEST);
    const auto check_frontend = [&] {
        Require(CGLGetCurrentContext() == frontend.current, "The caller's CGL context was not restored");
        std::array<GLint, 4> viewport{};
        glGetIntegerv(GL_VIEWPORT, viewport.data());
        Require(viewport == std::array<GLint, 4>{11, 13, 201, 207} && glIsEnabled(GL_SCISSOR_TEST) &&
                glGetError() == GL_NO_ERROR, "The core changed the caller's OpenGL state");
    };

    const Launch launch{original.string(), "nightshade-system:ps2:test:harbor-lights.elf", "play", "1f272327",
                        bios.string(), saves.string(), {}, settings.string()};
    TestHost host;
    Session session(host);
    auto invalid = launch;
    invalid.game_path = broken.string();
    Require(!session.Open(api, invalid), "Truncated PS2 ELF was accepted");
    invalid.game_path = misleading.string();
    invalid.game_key = "nightshade-system:ps2:test:harbor-lights.iso";
    Require(!session.Open(api, invalid), "PS2 disc-extension input was accepted");
    invalid = launch;
    invalid.game_key = "nightshade-system:psp:test:harbor-lights.elf";
    Require(!session.Open(api, invalid), "Wrong-system PS2 ELF was accepted");
    Require(!session.OpenForContinue(api, launch) && !session.InspectSnapshotIdentity(api, launch),
            "The diagnostic offered a persistent resume or snapshot identity");
    check_frontend();

    const auto open = [&] {
        if (!session.Open(api, launch)) throw std::runtime_error(session.Error());
        Require(!session.AllowsSaveStates() && session.SaveStatus() == SaveReadiness::unavailable,
                "The diagnostic offered saves or states");
        check_frontend();
    };
    const auto wait_for_image = [&](Image expected, unsigned max_frames) {
        host.image = Image::unknown;
        for (unsigned tick = 0; tick < max_frames && host.image != expected; ++tick) {
            if (!session.Run()) throw std::runtime_error(session.Error());
            check_frontend();
        }
        Require(host.image == expected, "The original PS2 diagnostic did not present the expected color");
    };
    const auto close = [&] {
        Require(session.SaveRamForExit() && session.Close(), "The diagnostic could not close cleanly");
        check_frontend();
        Require(!host.game.current && !host.framebuffer, "The core retained its CGL resources");
    };

    open();
    wait_for_image(Image::idle, 400);
    host.cross = true;
    wait_for_image(Image::pressed, 240);
    host.cross = false;
    wait_for_image(Image::idle, 100);
    Require(host.polls && host.frames >= 3, "The core did not provide input polls and hardware frames");
    Require(!session.SaveState(1) && !session.LoadState(1), "The diagnostic accepted a save-state request");
    close();
    open();
    wait_for_image(Image::idle, 400);
    close();

    Require(Read(original) == bytes && Read(saves / "untouched") == "save sentinel", "Original data changed");
    Require(fs::is_empty(bios) && fs::is_empty(settings) &&
            std::distance(fs::directory_iterator(saves), fs::directory_iterator()) == 1,
            "The diagnostic created persistent files");
    std::cout << "PASS: PS2 ELF boot, Cross press and release, isolated CGL state, clean reopen, and no saves.\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
