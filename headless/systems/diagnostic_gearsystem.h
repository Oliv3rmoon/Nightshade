// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <string_view>
#include <vector>

namespace Nightshade::Retro::Test {
inline constexpr std::size_t kGearPad = 4, kGearStart = 5, kGearSavedAtBoot = 6, kGearState = 7, kGearPad2 = 8;
inline constexpr std::size_t kGearBattery = 0x20, kGearBatterySize = 0x8000;
inline constexpr std::uint8_t GearSaveValue(bool handheld) { return handheld ? 0x47 : 0x53; }

inline std::vector<std::uint8_t> DiagnosticGearsystem(bool handheld) {
    // Each original 64 KiB cartridge uses the banked Sega mapper. Mode 4 draws
    // a panel inside either console's visible area. Button 1 changes its color
    // and writes a signature to cartridge RAM through the mapper registers.
    std::vector<std::uint8_t> rom(0x10000);
    std::size_t position = 0;
    const auto emit = [&](std::initializer_list<std::uint8_t> bytes) {
        position = std::copy(bytes.begin(), bytes.end(), rom.begin() + position) - rom.begin();
    };
    const auto load = [&](std::uint16_t address) {
        emit({0x3a, static_cast<std::uint8_t>(address), static_cast<std::uint8_t>(address >> 8)});
    };
    const auto store = [&](std::uint16_t address) {
        emit({0x32, static_cast<std::uint8_t>(address), static_cast<std::uint8_t>(address >> 8)});
    };
    const auto output = [&](std::uint8_t port, std::uint8_t value) { emit({0x3e, value, 0xd3, port}); };
    const auto vdp_address = [&](std::uint16_t address) {
        output(0xbf, static_cast<std::uint8_t>(address));
        output(0xbf, static_cast<std::uint8_t>(address >> 8));
    };
    const auto color = [&](std::uint8_t index, std::uint8_t sms, std::uint8_t gg_low, std::uint8_t gg_high) {
        vdp_address(0xc000 | (handheld ? index * 2 : index));
        output(0xbe, handheld ? gg_low : sms);
        if (handheld) output(0xbe, gg_high);
    };
    const auto jump = [&](std::size_t address) {
        emit({0xc3, static_cast<std::uint8_t>(address), static_cast<std::uint8_t>(address >> 8)});
    };
    const auto store_literal = [&](std::uint16_t address, std::uint8_t value) {
        emit({0x3e, value});
        store(address);
    };
    constexpr std::uint16_t ram = 0xc000, battery = 0x8000 + kGearBattery;
    constexpr std::uint16_t tiles = 0x1000, tile_map = 0x1100;
    jump(0x100);
    position = 0x38;
    emit({0xed, 0x4d}); // RETI (video interrupts are disabled)
    position = 0x66;
    emit({0xf5}); // SMS Pause raises NMI, preserve AF
    load(ram + kGearStart);
    emit({0x3c});
    store(ram + kGearStart);
    emit({0xf1, 0xed, 0x45}); // POP AF; RETN
    position = 0x100;
    emit({0xf3, 0x31, 0xf0, 0xdf}); // DI; LD SP,$DFF0
    store_literal(0xfffc, 0x08); // Enable battery RAM at $8000 without switching the code bank.
    load(battery);
    store(ram + kGearSavedAtBoot);
    store_literal(ram + 0, 'N');
    store_literal(ram + 1, 'S');
    store_literal(ram + 2, handheld ? 'G' : 'M');
    store_literal(ram + 3, '1');
    store_literal(ram + kGearStart, handheld ? 0x80 : 0);
    store_literal(ram + kGearState, 0);

    vdp_address(0x8100); // display blank during setup
    vdp_address(0x8004); // Mode 4, 192 lines
    vdp_address(0x82ff); // name table at $3800
    vdp_address(0x857e); // sprite attribute table at $3F00
    vdp_address(0x8700); // backdrop color 0
    vdp_address(0x8800); // horizontal scroll
    vdp_address(0x8900); // vertical scroll
    color(0, 0, 0, 0);
    color(1, 0x20, 0x00, 0x06); // dark blue background
    color(2, 0x03, 0x0f, 0); // red panel
    color(3, 0x0f, 0xdf, 0); // warm stripes
    vdp_address(0x4000);
    emit({0x21, static_cast<std::uint8_t>(tiles), static_cast<std::uint8_t>(tiles >> 8)});
    emit({0x01, 0xbe, 96, 0xed, 0xb3}); // LD BC,96:$BE; OTIR (three VDP tiles)
    vdp_address(0x7800);
    emit({0x21, static_cast<std::uint8_t>(tile_map), static_cast<std::uint8_t>(tile_map >> 8)});
    for (unsigned page = 0; page < 7; ++page) emit({0x01, 0xbe, 0, 0xed, 0xb3}); // 32 x 28 entries
    vdp_address(0x7f00);
    output(0xbe, 0xd0); // end sprite list
    vdp_address(0x8140); // display on

    if (handheld) output(0x06, 0xff); // route all PSG channels to both speakers
    for (const std::uint8_t value : {0x83, 0x12, 0x94, 0xbf, 0xdf, 0xff}) output(0x7f, value);

    const auto poll = position;
    emit({0xdb, 0xbf, 0xe6, 0x80, 0x28, 0xfa}); // wait for VBlank; read clears its status
    if (handheld) {
        emit({0xdb, 0x00, 0xe6, 0x80}); // Start on the Game Gear control port
        store(ram + kGearStart);
    }
    emit({0xdb, 0xdd, 0xe6, 0x0c}); // active-low second player's buttons on the console I/O port
    store(ram + kGearPad2);
    emit({0xdb, 0xdc, 0xe6, 0x30}); // read active-low Button 1 and Button 2
    store(ram + kGearPad);
    emit({0xe6, 0x10, 0x28, 0}); // JR Z to Button 1 held
    const auto branch = position - 1;
    color(2, 0x03, 0x0f, 0);
    jump(poll);
    rom[branch] = static_cast<std::uint8_t>(position - branch - 1);
    color(2, 0x0c, 0xf0, 0); // green panel
    store_literal(battery, GearSaveValue(handheld));
    jump(poll);

    for (unsigned y = 0; y < 8; ++y) {
        rom[tiles + 4 * y] = 0xff; // color 1
        rom[tiles + 32 + 4 * y + 1] = 0xff; // color 2
        rom[tiles + 64 + 4 * y] = 0xff;
        rom[tiles + 64 + 4 * y + 1] = 0xff; // color 3
    }
    for (unsigned y = 7; y <= 16; ++y) {
        for (unsigned x = 10; x <= 21; ++x)
            rom[tile_map + (y * 32 + x) * 2] = (y == 7 || y == 16) ? 2 : 1;
    }
    constexpr std::size_t header = 0x7ff0;
    constexpr std::string_view format_signature = "TMR SEGA";
    std::copy(format_signature.begin(), format_signature.end(), rom.begin() + header);
    std::uint16_t checksum = 0;
    for (std::size_t i = 0; i < rom.size(); ++i) {
        if (i < header || i >= header + 16) checksum += rom[i];
    }
    rom[header + 10] = static_cast<std::uint8_t>(checksum);
    rom[header + 11] = static_cast<std::uint8_t>(checksum >> 8);
    rom[header + 15] = handheld ? 0x7e : 0x4e; // region and 64 KiB size code
    return rom;
}
} // namespace Nightshade::Retro::Test
