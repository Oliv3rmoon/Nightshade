// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <vector>

namespace Nightshade::Retro::Test {
constexpr unsigned kVsPort1 = 2, kVsPort2 = 3, kVsMarkerOffset = 4, kVsStateByte = 8;
constexpr std::array<std::uint8_t, 4> kVsMarker{0x56, 0x53, 0xd9, 0x42};
constexpr std::uint8_t kVsCoin1 = 0x20, kVsCoin2 = 0x40, kVsCoinMask = kVsCoin1 | kVsCoin2;

// Original 16 KiB VS. UniSystem mapper 0 cartridge with a 2C03 PPU and 8 KiB PRG NVRAM.
// It produces a checkerboard and pulse tone while copying cabinet inputs to internal RAM.
inline std::vector<std::uint8_t> DiagnosticVS() {
    constexpr unsigned header_size = 16, prg_size = 16384, chr_size = 8192;
    std::vector<std::uint8_t> rom(header_size + prg_size + chr_size, 0);
    constexpr std::uint8_t header[]{'N', 'E', 'S', 0x1a, 1, 1, 2, 0x09, 0, 0, 0x70};
    std::copy(std::begin(header), std::end(header), rom.begin());
    constexpr std::uint8_t init[]{
        0x78,0xd8,0xa2,0xff,0x9a,0xe8,                     // SEI; CLD; set stack; X=0
        0x8e,0,0x20,0x8e,1,0x20,0x8e,0x10,0x40,           // turn off PPU rendering and DMC IRQ
        0x2c,2,0x20,0x10,0xfb,0x2c,2,0x20,0x10,0xfb,       // wait two PPU vblanks
        0xee,0,0x60,0x86,kVsStateByte,                     // increment boot count; clear state test byte
        0xa9,0x3f,0x8d,6,0x20,0xa9,0,0x8d,6,0x20,          // background palette address
        0xa9,0x0f,0x8d,7,0x20,0xa9,0x21,0x8d,7,0x20,
        0xa9,0x16,0x8d,7,0x20,0xa9,0x30,0x8d,7,0x20,
        0xa9,0x20,0x8d,6,0x20,0xa9,0,0x8d,6,0x20,          // nametable address
        0xa2,0,0xa0,4,0x8d,7,0x20,0xe8,0xd0,0xfa,0x88,0xd0,0xf7, // clear 1 KiB
        0x8d,5,0x20,0x8d,5,0x20,0xa9,0x0a,0x8d,1,0x20,    // zero scroll; display background
        0xa9,1,0x8d,0x15,0x40,0xa9,0xbf,0x8d,0,0x40,       // enable pulse 1; constant volume
        0xa9,0,0x8d,1,0x40,0xa9,0xf0,0x8d,2,0x40,
        0xa9,8,0x8d,3,0x40,                               // pitch timer
        0xa9,kVsMarker[0],0x85,kVsMarkerOffset,
        0xa9,kVsMarker[1],0x85,kVsMarkerOffset+1,
        0xa9,kVsMarker[2],0x85,kVsMarkerOffset+2,
        0xa9,kVsMarker[3],0x85,kVsMarkerOffset+3,
    };
    constexpr unsigned loop_address = 0x8000 + sizeof(init);
    constexpr std::uint8_t loop[]{
        0xad,0x16,0x40,0x29,0x7c,0x85,kVsPort1,            // coins, service and DIP 1–2
        0xad,0x17,0x40,0x29,0xfc,0x85,kVsPort2,            // DIP 3–8
        0x4c,loop_address & 255,loop_address >> 8,
    };
    std::copy(std::begin(init), std::end(init), rom.begin() + header_size);
    std::copy(std::begin(loop), std::end(loop), rom.begin() + header_size + sizeof(init));
    for (unsigned offset : {0x3ffa, 0x3ffc, 0x3ffe}) rom[header_size + offset + 1] = 0x80;
    for (unsigned row = 0; row < 8; ++row)
        rom[header_size + prg_size + row] = row & 1 ? 0xaa : 0x55;
    return rom;
}
} // namespace Nightshade::Retro::Test
