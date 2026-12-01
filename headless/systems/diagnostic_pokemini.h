// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <cassert>
#include <cstdint>
#include <initializer_list>
#include <vector>

namespace Nightshade::Retro::Test {

inline constexpr std::size_t kPokeMiniMarkerOffset = 0x3f0;
inline constexpr std::array<std::uint8_t, 4> kPokeMiniMarker{'N', 'Q', 'P', 'M'};
inline constexpr std::size_t kPokeMiniFrameOffset = 0x3f4;
inline constexpr std::size_t kPokeMiniKeyOffset = 0x3f5;
inline constexpr std::size_t kPokeMiniPowerOffset = 0x3f6;
inline constexpr std::uint8_t kPokeMiniKeyA = 0x01; // Active low.

// An original Minx program using PokeMini's bundled FreeBIOS startup. It draws
// a fixed dark band, an A-controlled band, and an animated stripe band.
inline std::vector<std::uint8_t> DiagnosticPokeMini() {
    std::vector<std::uint8_t> rom(16 * 1024);
    std::size_t pc = 0x2100;
    const auto emit = [&](std::initializer_list<std::uint8_t> bytes) {
        for (const auto byte : bytes) rom.at(pc++) = byte;
    };
    const auto branch = [&](std::uint8_t opcode, std::size_t target) {
        const auto operand = pc + 1;
        emit({opcode, 0});
        const auto distance = static_cast<int>(target) - static_cast<int>(operand);
        assert(distance >= -128 && distance <= 127);
        rom[operand] = static_cast<std::uint8_t>(distance);
    };
    const auto patch_forward = [&](std::size_t operand) {
        assert(pc >= operand && pc - operand <= 127);
        rom[operand] = static_cast<std::uint8_t>(pc - operand);
    };
    const auto read_ram = [&](std::size_t offset) {
        assert(offset < 0x1000);
        emit({0xce, 0xd0, static_cast<std::uint8_t>(offset), static_cast<std::uint8_t>(0x10 + (offset >> 8))});
    };
    const auto store_ram = [&](std::size_t offset) {
        assert(offset < 0x1000);
        emit({0xce, 0xd4, static_cast<std::uint8_t>(offset), static_cast<std::uint8_t>(0x10 + (offset >> 8))});
    };
    const auto write_register = [&](std::uint8_t reg, std::uint8_t value) { emit({0xdd, reg, value}); };

    emit({'M', 'N'}); // FreeBIOS cartridge signature, followed by code at 0x2102.
    emit({0x9f, 0xc0, 0xb4, 0x20}); // Mask interrupts; index I/O registers from N=0x20.
    for (std::size_t i = 0; i < kPokeMiniMarker.size(); ++i) {
        emit({0xb0, kPokeMiniMarker[i]});
        store_ram(kPokeMiniMarkerOffset + i);
    }
    emit({0xb0, 0});
    store_ram(kPokeMiniFrameOffset);

    write_register(0x81, 0x08); // Display copy every second 72 Hz frame.
    write_register(0x80, 0x08); // Copy CPU framebuffer to LCD, with tile and sprite rendering off.

    write_register(0x19, 0x20); // Enable the primary oscillator.
    write_register(0x1d, 0x00); // Clock timer 3 from that oscillator.
    write_register(0x1c, 0x0a); // 125 kHz timer clock.
    write_register(0x4a, 0x1b);
    write_register(0x4b, 0x01); // 284 clocks per period gives approximately 440 Hz.
    write_register(0x4c, 0x8d);
    write_register(0x4d, 0x00); // Half-period output pivot.
    write_register(0x71, 0x02); // Medium PWM audio volume.
    write_register(0x48, 0x86); // Reload and enable the 16-bit timer.

    const auto frame = pc;
    // Begin near the start of the display period so the CPU finishes painting
    // before the PRC transfers its framebuffer to the LCD.
    emit({0x44, 0x8a, 0x32, 0x10}); // Read PRC counter and compare to 0x10.
    branch(0xe5, frame); // Wait while counter >= 0x10.
    read_ram(kPokeMiniFrameOffset);
    emit({0x80}); // Increment A.
    store_ram(kPokeMiniFrameOffset);
    emit({0x22, 0x08, 0xe6, 0}); // Alternate stripe phase every eight frames.
    const auto first_phase = pc - 1;
    emit({0xb0, 0x55, 0xf1, 0});
    const auto phase_ready = pc - 1;
    patch_forward(first_phase);
    emit({0xb0, 0xaa});
    patch_forward(phase_ready);
    emit({0x58}); // Preserve the animation pattern in H.
    emit({0x44, 0x52}); // Read active-low keypad.
    store_ram(kPokeMiniKeyOffset);
    emit({0x22, 0x80, 0xe7, 0}); // Keep running while the active-low Power button is released.
    const auto power_released = pc - 1;
    emit({0xb0, 1});
    store_ram(kPokeMiniPowerOffset);
    emit({0xce, 0xae}); // HALT on Power so the core exercises its ordinary exit path.
    patch_forward(power_released);

    emit({0xc6, 0x00, 0x10, 0xb2, 8}); // Framebuffer pointer X, eight 8-pixel pages in L.
    const auto page = pc;
    const auto draw_band = [&] {
        emit({0xb1, 32});
        const auto pixel = pc;
        emit({0x60, 0x92, 0x89}); // Store display byte through X, advance X, decrement B.
        branch(0xe7, pixel);
    };
    emit({0xb0, 0xff});
    draw_band();
    read_ram(kPokeMiniKeyOffset);
    emit({0x22, kPokeMiniKeyA, 0xe6, 0});
    const auto pressed = pc - 1;
    emit({0xb0, 0x00, 0xf1, 0});
    const auto key_ready = pc - 1;
    patch_forward(pressed);
    emit({0xb0, 0xff});
    patch_forward(key_ready);
    draw_band();
    emit({0x43}); // Restore animation pattern from H.
    draw_band();
    emit({0x8a});
    branch(0xe7, page);

    const auto leave_start = pc;
    emit({0x44, 0x8a, 0x32, 0x10});
    branch(0xe4, leave_start); // Wait until counter >= 0x10 before looking for rollover.
    branch(0xf1, frame);
    return rom;
}

} // namespace Nightshade::Retro::Test
