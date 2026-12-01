// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "param_sfo.h"

#include <array>
#include <optional>

namespace Nightshade::Systems::HomebrewPsp {

inline constexpr std::size_t kMaxElfBytes = 8u << 20;
inline constexpr std::size_t kMaxPbpBytes = 16u << 20;

// The core only receives DATA.PSP. Media, PARAM.SFO and DATA.PSAR never reach it.
inline std::optional<std::size_t> PbpElfOffset(std::span<const std::uint8_t> bytes) {
    constexpr std::size_t header_size = 40;
    if (bytes.size() < header_size || bytes.size() > kMaxPbpBytes ||
        ParamSfo::Little(bytes.first(4)) != 0x50425000u ||
        ParamSfo::Little(bytes.subspan(4, 4)) != 0x00010000u) return {};
    std::array<std::size_t, 8> offsets;
    std::size_t previous = header_size;
    for (std::size_t i = 0; i < offsets.size(); ++i) {
        const auto offset = ParamSfo::Little(bytes.subspan(8 + i * 4, 4));
        if (offset < previous || offset > bytes.size()) return {};
        previous = offsets[i] = offset;
    }
    if (offsets[0] != header_size || offsets[7] != bytes.size()) return {};
    const auto elf = bytes.subspan(offsets[6]);
    if (elf.size() < 52 || elf.size() > kMaxElfBytes ||
        ParamSfo::Little(elf.first(4)) != 0x464c457fu ||
        elf[4] != 1 || elf[5] != 1 || elf[6] != 1 ||
        ParamSfo::Little(elf.subspan(16, 2)) != 2 || ParamSfo::Little(elf.subspan(18, 2)) != 8) return {};
    bool application = false, bootable = false;
    const auto metadata = bytes.subspan(offsets[0], offsets[1] - offsets[0]);
    if (!ParamSfo::Visit(metadata, [&](std::string_view key, std::uint32_t type, std::span<const std::uint8_t> value) {
        if (key == "CATEGORY") {
            if (application || type != 0x0204 || value.size() != 3 ||
                value[0] != 'M' || value[1] != 'G' || value[2] != 0) return false;
            application = true;
        } else if (key == "BOOTABLE") {
            if (bootable || type != 0x0404 || value.size() != 4 || ParamSfo::Little(value) != 1) return false;
            bootable = true;
        }
        return true;
    }) || !application || !bootable) return {};
    return offsets[6];
}

} // namespace Nightshade::Systems::HomebrewPsp
