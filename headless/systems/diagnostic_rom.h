// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <vector>
namespace Nightshade::Retro::Test {
inline std::vector<std::uint8_t> DiagnosticGB(bool color = false) {
    std::vector<std::uint8_t> rom(32768, 0);
    rom[0x100] = 0xc3; rom[0x101] = 0x50; rom[0x102] = 0x01; // JP $0150
    // Four format-identification bytes required by the core's GB detector. No boot
    // logo or firmware is included; the diagnostic starts through the core's HLE boot.
    rom[0x104] = 0xce; rom[0x105] = 0xed; rom[0x106] = 0x66; rom[0x107] = 0x66;
    std::memcpy(rom.data() + 0x134, "NIGHTSHADE TEST", 14);
    rom[0x143] = color ? 0x80 : 0;
    rom[0x147] = 0x03; // MBC1 + RAM + battery
    rom[0x149] = 0x02; // 8 KiB RAM
    for (unsigned i = 0x134; i <= 0x14c; ++i) rom[0x14d] = rom[0x14d] - rom[i] - 1;
    const std::uint8_t code[]{
        0xf3, 0x31,0xfe,0xff,                        // DI; SP=$fffe
        0x3e,0x0a,0xea,0x00,0x00,                   // enable battery RAM
        0xfa,0x00,0xa0,0x3c,0xea,0x00,0xa0,         // increment persistent boot counter
        0x3e,0x00,0xe0,0x40,0x3e,0xe4,0xe0,0x47,   // LCD off; grayscale palette
        0x21,0x00,0x80,0x06,0x10,0x3e,0xaa,         // first tile at $8000, 16 bytes
        0x22,0xee,0xff,0x05,0x20,0xfa,              // alternating tile rows
        0x3e,0x91,0xe0,0x40,                        // LCD on
        0x3e,0x80,0xe0,0x26,0x3e,0x77,0xe0,0x24,   // sound on, stereo volume
        0x3e,0xff,0xe0,0x25,0x3e,0x80,0xe0,0x11,
        0x3e,0xf3,0xe0,0x12,0x3e,0x00,0xe0,0x13,
        0x3e,0x87,0xe0,0x14,                        // square-wave tone
        0x3e,0x10,0xe0,0x00,0xf0,0x00,0xea,0x01,0xa0,0xea,0x01,0xc0,0x18,0xf2 // joypad -> battery and work RAM
    };
    std::copy(std::begin(code), std::end(code), rom.begin() + 0x150);
    return rom;
}
#include "diagnostic_gba.inc"
inline std::vector<std::uint8_t> DiagnosticGBA() {
    std::vector<std::uint8_t> rom(32768, 0);
    std::copy(std::begin(kDiagnosticGBA), std::end(kDiagnosticGBA), rom.begin());
    return rom;
}
} // namespace Nightshade::Retro::Test
