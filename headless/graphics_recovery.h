// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <string>
#include <string_view>

namespace Eden {

enum class GraphicsBackend { OpenGL, Vulkan };
inline const char* BackendName(GraphicsBackend backend) {
    return backend == GraphicsBackend::OpenGL ? "OpenGL" : "Vulkan";
}

namespace GraphicsRecovery {

enum class Failure { renderer_init, memory };
enum class Mode { none, use_opengl, use_vulkan, lower_resolution };
inline constexpr int kLowResolution = 0;

constexpr Mode Choose(Failure failure, GraphicsBackend used, bool has_vulkan, Mode active) {
    if (active != Mode::none) return Mode::none;
    if (failure == Failure::memory) return Mode::lower_resolution;
    if (!has_vulkan) return Mode::none;
    return used == GraphicsBackend::Vulkan ? Mode::use_opengl : Mode::use_vulkan;
}

constexpr GraphicsBackend Renderer(GraphicsBackend configured, Mode mode) {
    if (mode == Mode::use_opengl) return GraphicsBackend::OpenGL;
    if (mode == Mode::use_vulkan) return GraphicsBackend::Vulkan;
    return configured;
}

inline bool IsMemoryError(std::string_view error) {
    return error.find("OUT_OF_DEVICE_MEMORY") != error.npos || error.find("OUT_OF_HOST_MEMORY") != error.npos;
}

struct Offer {
    std::string file;
    std::uint64_t title = 0;
    Mode mode = Mode::none;
    bool graphics_failure = false;

    Mode For(std::string_view candidate, std::uint64_t id) const {
        return id != 0 && id == title && candidate == file ? mode : Mode::none;
    }
};

} // namespace GraphicsRecovery
} // namespace Eden
