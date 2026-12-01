// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstdint>
#include <cstring>
#include <vector>
namespace Nightshade::Retro::Test {
#include "diagnostic_ds.inc"
inline std::vector<std::uint8_t> DiagnosticDS() {
    // Ordinary cartridge layout exercises EEPROM and state support. All code
    // and header bytes are original; no commercial logo or secure area is used.
    std::vector<std::uint8_t> rom(128 * 1024);
    std::memcpy(rom.data(), "NIGHTSHADE  NQDS00", 18);
    const auto put = [&](unsigned at, std::uint32_t value) {
        for (unsigned i=0; i<4; ++i) rom[at+i] = value >> (i*8);
    };
    put(0x20, 0x8000); put(0x24, 0x02000004); put(0x28, 0x02000000); put(0x2c, sizeof(kDSArm9));
    put(0x30, 0x9000); put(0x34, 0x03800000); put(0x38, 0x03800000); put(0x3c, sizeof(kDSArm7));
    put(0x80, rom.size()); put(0x84, 0x4000);
    std::memcpy(rom.data()+0x8000, kDSArm9, sizeof(kDSArm9));
    std::memcpy(rom.data()+0x9000, kDSArm7, sizeof(kDSArm7));
    // The core's cartridge loader requires this conventional header marker.
    // The logo field itself remains blank; no logo bytes are included.
    rom[0x15c]=0x56; rom[0x15d]=0xcf;
    std::uint16_t crc=0xffff;
    for (unsigned i=0; i<0x15e; ++i) {
        crc ^= rom[i];
        for (unsigned bit=0; bit<8; ++bit) crc = (crc>>1) ^ ((crc&1) ? 0xa001 : 0);
    }
    rom[0x15e]=crc; rom[0x15f]=crc>>8;
    return rom;
}
} // namespace Nightshade::Retro::Test
