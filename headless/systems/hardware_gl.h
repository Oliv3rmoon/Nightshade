// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "libretro/libretro.h"
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GL/glcorearb.h>
#include <cstdint>

namespace Nightshade::Retro {
// A shared texture, but independent GL state: cores may bind programs, VAOs,
// scissor rectangles and pixel buffers without corrupting the launcher.
// The caller keeps its EGL display and surfaces alive until Close().
class HardwareGL {
public:
    HardwareGL() = default;
    HardwareGL(const HardwareGL&) = delete;
    HardwareGL& operator=(const HardwareGL&) = delete;
    ~HardwareGL() { Close(); }
    static bool Supports(const retro_hw_render_callback& request) {
        return request.context_type == RETRO_HW_CONTEXT_OPENGL_CORE && request.context_reset &&
            ((request.version_major == 3 && request.version_minor >= 2 && request.version_minor <= 3) ||
            (request.version_major == 4 && request.version_minor <= 6)) && !request.debug_context;
    }
    bool Open(const retro_hw_render_callback& request, const retro_game_geometry& geometry) {
        if (context_ != EGL_NO_CONTEXT || !Supports(request) || !geometry.max_width || !geometry.max_height ||
            geometry.max_width > 4096 || geometry.max_height > 4096) return false;
        display_ = eglGetCurrentDisplay(); frontend_ = eglGetCurrentContext();
        draw_ = eglGetCurrentSurface(EGL_DRAW); read_ = eglGetCurrentSurface(EGL_READ);
        if (display_ == EGL_NO_DISPLAY || frontend_ == EGL_NO_CONTEXT) return false;
        EGLint config_id = 0, count = 0;
        if (!eglQueryContext(display_, frontend_, EGL_CONFIG_ID, &config_id)) return false;
        const EGLint config_attributes[]{EGL_CONFIG_ID, config_id, EGL_NONE};
        EGLConfig config{};
        if (!eglChooseConfig(display_, config_attributes, &config, 1, &count) || count != 1) return false;
        const EGLint attributes[]{EGL_CONTEXT_MAJOR_VERSION_KHR, static_cast<EGLint>(request.version_major),
            EGL_CONTEXT_MINOR_VERSION_KHR, static_cast<EGLint>(request.version_minor),
            EGL_CONTEXT_OPENGL_PROFILE_MASK_KHR, EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT_KHR, EGL_NONE};
        context_ = eglCreateContext(display_, config, frontend_, attributes);
        if (context_ == EGL_NO_CONTEXT || !Enter()) { Close(); return false; }
        GLint maximum = 0; glGetIntegerv(GL_MAX_TEXTURE_SIZE, &maximum);
        if (geometry.max_width > static_cast<unsigned>(maximum) || geometry.max_height > static_cast<unsigned>(maximum)) {
            Close(); return false;
        }
        width_ = geometry.max_width; height_ = geometry.max_height;
        glGenTextures(1, &texture_); glBindTexture(GL_TEXTURE_2D, texture_);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width_, height_, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glGenFramebuffers(1, &framebuffer_); glBindFramebuffer(GL_FRAMEBUFFER, framebuffer_);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture_, 0);
        if (request.depth) {
            glGenRenderbuffers(1, &depth_); glBindRenderbuffer(GL_RENDERBUFFER, depth_);
            glRenderbufferStorage(GL_RENDERBUFFER, request.stencil ? GL_DEPTH24_STENCIL8 : GL_DEPTH_COMPONENT24, width_, height_);
            glFramebufferRenderbuffer(GL_FRAMEBUFFER, request.stencil ? GL_DEPTH_STENCIL_ATTACHMENT : GL_DEPTH_ATTACHMENT,
                                      GL_RENDERBUFFER, depth_);
        }
        if (!texture_ || !framebuffer_ || glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE ||
            glGetError() != GL_NO_ERROR) { Close(); return false; }
        glViewport(0, 0, width_, height_);
        glClearColor(0, 0, 0, 1);
        glClear(GL_COLOR_BUFFER_BIT | (request.depth ? GL_DEPTH_BUFFER_BIT : 0) |
                (request.depth && request.stencil ? GL_STENCIL_BUFFER_BIT : 0));
        return true;
    }
    bool Enter() { return Switch(context_); }
    bool Leave() { return Switch(frontend_); }
    void Close() {
        if (context_ != EGL_NO_CONTEXT) {
            if (Enter()) {
                if (depth_) glDeleteRenderbuffers(1, &depth_);
                if (framebuffer_) glDeleteFramebuffers(1, &framebuffer_);
                if (texture_) glDeleteTextures(1, &texture_);
                if (!Leave()) eglMakeCurrent(display_, draw_, read_, frontend_);
            } else {
                // Context loss must not leave a core context current while the
                // frontend handles the error. No GL deletion is safe here.
                eglMakeCurrent(display_, draw_, read_, frontend_);
            }
            eglDestroyContext(display_, context_);
        }
        context_ = frontend_ = EGL_NO_CONTEXT; display_ = EGL_NO_DISPLAY;
        draw_ = read_ = EGL_NO_SURFACE;
        texture_ = framebuffer_ = depth_ = width_ = height_ = 0;
    }
    std::uintptr_t Framebuffer() const { return framebuffer_; }
    static retro_proc_address_t ProcAddress(const char* name) {
        return reinterpret_cast<retro_proc_address_t>(eglGetProcAddress(name));
    }
    unsigned Texture() const { return texture_; }
    unsigned Width() const { return width_; }
    unsigned Height() const { return height_; }
private:
    bool Switch(EGLContext target) {
        if (target == EGL_NO_CONTEXT || display_ == EGL_NO_DISPLAY) return false;
        if (eglGetCurrentContext() == target) return true;
        // GPU-side ordering prevents the next context from reading a texture
        // still being written, without stalling the CPU for every frame.
        GLsync fence = glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
        if (!fence) return false;
        glFlush();
        if (!eglMakeCurrent(display_, draw_, read_, target)) { glDeleteSync(fence); return false; }
        glWaitSync(fence, 0, GL_TIMEOUT_IGNORED); glDeleteSync(fence);
        return true;
    }
    EGLDisplay display_ = EGL_NO_DISPLAY;
    EGLContext context_ = EGL_NO_CONTEXT, frontend_ = EGL_NO_CONTEXT;
    EGLSurface draw_ = EGL_NO_SURFACE, read_ = EGL_NO_SURFACE;
    GLuint texture_ = 0, framebuffer_ = 0, depth_ = 0;
    unsigned width_ = 0, height_ = 0;
};
} // namespace Nightshade::Retro
