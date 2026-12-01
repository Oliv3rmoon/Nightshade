// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstddef>
#include <cstdint>

namespace Nightshade::Retro::Test {
inline constexpr std::size_t kPspMinimumWorkRamSize = 32u << 20;
inline constexpr std::uint32_t kPspMarkerValue = 0x53474152;
enum class PspMarker : std::size_t { ready, frame, buttons, x, y, beacons, audio_blocks };

inline std::uint32_t PspWorkMarker(const void* memory, PspMarker marker) {
    const auto* bytes = static_cast<const std::uint8_t*>(memory) + 0x904000 + 4 * static_cast<std::size_t>(marker);
    return std::uint32_t{bytes[0]} | (std::uint32_t{bytes[1]} << 8) |
           (std::uint32_t{bytes[2]} << 16) | (std::uint32_t{bytes[3]} << 24);
}
}
