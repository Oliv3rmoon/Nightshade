// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "diagnostic_snes.h"
#include <array>

namespace Nightshade::Retro::Test {
inline constexpr std::size_t kSatellaviewPackMarker = 0x1ff0;
inline constexpr std::size_t kSatellaviewPsRamMarker = 0x1ff1;
inline constexpr std::size_t kSatellaviewFlashBefore = 0x1ff2;
inline constexpr std::size_t kSatellaviewFlashAfter = 0x1ff3;
inline constexpr std::size_t kSatellaviewFlashByte = 0x100;
inline constexpr std::uint8_t kSatellaviewPackValue = 0x52;
inline constexpr std::uint8_t kSatellaviewPsRamValue = 0x39;
inline constexpr std::uint8_t kSatellaviewFlashValue = 0x5a;
inline constexpr std::uint8_t kSatellaviewPsRamPressed = 0x73;
inline constexpr std::uint8_t kSatellaviewFlashPressed = 0x1a;

// Synthetic memory pack. The reset shim calls this subroutine in bank $40.
inline std::vector<std::uint8_t> DiagnosticSatellaviewPack() {
    std::vector<std::uint8_t> pack(1024 * 1024, 0xff);
    constexpr std::array code{std::uint8_t{0xa9}, kSatellaviewPackValue, std::uint8_t{0x8f},
        std::uint8_t{0xf0}, std::uint8_t{0x1f}, std::uint8_t{0x7e}, std::uint8_t{0x6b}};
    std::copy(code.begin(), code.end(), pack.begin()); // LDA marker; STA $7E1FF0; RTL
    return pack;
}

inline void FinishSatellaviewDiagnostic(std::vector<std::uint8_t>& rom, std::uint8_t flash_bank) {
    const bool firmware = flash_bank == 0x40;
    std::vector<std::uint8_t> boot{0x78,0xd8,0xa2,0xff,0x9a}; // SEI; CLD; LDX #$FF; TXS
    if (firmware) {
        boot.insert(boot.end(), {0x22,0x00,0x00,0x40}); // JSL to a routine in the separate memory pack
        boot.insert(boot.end(), {0xa9,kSatellaviewPsRamValue,0x8f,0x21,0x64,0x20}); // initialize BS-X PSRAM
    }
    boot.insert(boot.end(), {
        0xaf,0x00,0x01,flash_bank,0x8f,0xf2,0x1f,0x7e, // record flash before programming
        0xa9,0x40,0x8f,0x00,0x00,flash_bank, // byte program command at the flash command register
        0xa9,kSatellaviewFlashValue,0x8f,0x00,0x01,flash_bank,
        0x5c,0x00,0x80,0x00, // run the 65816/SPC700 input, video and audio diagnostic
    });
    std::copy(boot.begin(), boot.end(), rom.begin() + 0x1000);

    std::vector<std::uint8_t> frame{0xa5,0x02,0xf0,0}; // if A is pressed, change flash and PSRAM
    frame.insert(frame.end(), {0xa9,0x40,0x8f,0x00,0x00,flash_bank,
                              0xa9,kSatellaviewFlashPressed,0x8f,0x00,0x01,flash_bank});
    if (firmware)
        frame.insert(frame.end(), {0xa9,kSatellaviewPsRamPressed,0x8f,0x21,0x64,0x20});
    frame[3] = std::uint8_t(frame.size() - 4);
    frame.insert(frame.end(), {0xaf,0x00,0x01,flash_bank,0x8f,0xf3,0x1f,0x7e}); // actual flash in WRAM mailbox
    if (firmware)
        frame.insert(frame.end(), {0xaf,0x21,0x64,0x20,0x8f,0xf1,0x1f,0x7e}); // actual PSRAM
    frame.push_back(0x6b); // RTL
    std::copy(frame.begin(), frame.end(), rom.begin() + 0x1100);

    rom[0x7fd9] = 0; // NTSC/Japan
    rom[0x7ffc] = 0;
    rom[0x7ffd] = 0x90;
    std::fill(rom.begin() + 0x7fdc, rom.begin() + 0x7fe0, 0);
    unsigned checksum = 510;
    for (const auto value : rom) checksum += value;
    rom[0x7fdc] = std::uint8_t(~checksum);
    rom[0x7fdd] = std::uint8_t(~checksum >> 8);
    rom[0x7fde] = std::uint8_t(checksum);
    rom[0x7fdf] = std::uint8_t(checksum >> 8);
}

// Original diagnostic startup code and header, containing no retail BS-X firmware.
inline std::vector<std::uint8_t> DiagnosticBsxFirmware() {
    auto bios = DiagnosticSNES(0x105000, 0x009100); // SRAM from the BS-X cartridge mapper
    bios.resize(1024 * 1024);
    constexpr std::string_view title = "NIGHTSHADE BSX TEST  ";
    std::copy(title.begin(), title.end(), bios.begin() + 0x7fc0);
    bios[0x7fd6] = 0xe5; // Satellaview cartridge, with battery SRAM
    bios[0x7fd7] = 10; // 1 MiB ROM
    FinishSatellaviewDiagnostic(bios, 0x40);
    return bios;
}

inline std::vector<std::uint8_t> DiagnosticSlottedSatellaview() {
    auto rom = DiagnosticSNES(0x700000, 0x009100);
    constexpr std::array<std::uint8_t, 4> game_code{'Z','N','S','T'};
    std::copy(game_code.begin(), game_code.end(), rom.begin() + 0x7fb2);
    rom[0x7fda] = 0x33; // use the extended game code to select the BS memory pack slot
    FinishSatellaviewDiagnostic(rom, 0xc0);
    return rom;
}
} // namespace Nightshade::Retro::Test
