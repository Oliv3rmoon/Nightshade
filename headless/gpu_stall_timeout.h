// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

// gpu-stall-timeout.txt in the app's folder: how long Belladonna waits for a GPU that makes no
// progress before it gives the device up as lost (VK_ERROR_DEVICE_LOST, the `radv/ps5 stall:`
// report). The driver's own default is 10 s. A game whose single GPU submissions legitimately run
// longer can be given more time; the file holds a whole number of seconds. Belladonna 1.0.1 reads
// RADV_PS5_STALL_TIMEOUT_MS (milliseconds) once per process, the first time it checks for a stall.
namespace Eden::GpuStallTimeout {
inline constexpr const char* kFile = "gpu-stall-timeout.txt";
inline constexpr const char* kVariable = "RADV_PS5_STALL_TIMEOUT_MS";
// The driver's bounds (radv_ps5_winsys.c, RADV_PS5_STALL_MIN_MS and RADV_PS5_STALL_MAX_MS).
inline constexpr unsigned kMinSeconds = 2;
inline constexpr unsigned kMaxSeconds = 120;

// The file's seconds, clamped to [kMinSeconds, kMaxSeconds], or nothing when it is not one
// whole decimal number (spaces and line ends around it are allowed; "30s" or "1.5" are not).
inline std::optional<unsigned> ParseSeconds(std::string_view text) {
    constexpr std::string_view space = " \t\r\n";
    const auto first = text.find_first_not_of(space);
    if (first == std::string_view::npos) return std::nullopt;
    text = text.substr(first, text.find_last_not_of(space) - first + 1);
    std::uint64_t seconds = 0;
    for (const char c : text) {
        if (c < '0' || c > '9') return std::nullopt;
        if (seconds <= kMaxSeconds) seconds = seconds * 10 + std::uint64_t(c - '0');
    }
    if (seconds < kMinSeconds) return kMinSeconds;
    if (seconds > kMaxSeconds) return kMaxSeconds;
    return unsigned(seconds);
}

// The value of kVariable for those seconds.
inline std::string Milliseconds(unsigned seconds) {
    return std::to_string(std::uint64_t(seconds) * 1000);
}
} // namespace Eden::GpuStallTimeout
