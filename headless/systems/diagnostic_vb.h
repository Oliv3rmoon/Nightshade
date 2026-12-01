// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <algorithm>
#include <cassert>
#include <cstdint>
#include <string_view>
#include <vector>

namespace Nightshade::Retro::Test {

// Original V810 cartridge with three intensity bands and a stereo tone.
// The first band tracks right-pad Right, the second tracks A, and the third
// pulses every eight display frames. Both eyes receive the same picture.
inline std::vector<std::uint8_t> DiagnosticVB() {
    std::vector<std::uint8_t> rom(64 * 1024);
    std::size_t pc = 0;
    const auto word = [&](std::size_t offset, std::uint16_t value) {
        rom.at(offset) = value & 0xff;
        rom.at(offset + 1) = value >> 8;
    };
    const auto emit = [&](std::uint16_t value) { word(pc, value); pc += 2; };
    enum Instruction { add_i = 0x11, ori = 0x2c, andi = 0x2d, movhi = 0x2f,
                       ld_b = 0x30, ld_h = 0x31, st_b = 0x34, st_h = 0x35, st_w = 0x37 };
    const auto op = [&](Instruction opcode, unsigned src, unsigned dst) {
        emit((opcode << 10) | (dst << 5) | src);
    };
    const auto imm = [&](Instruction opcode, unsigned src, unsigned dst, std::uint16_t value) {
        op(opcode, src, dst);
        emit(value);
    };
    const auto load = [&](unsigned dst, std::uint32_t value) {
        imm(movhi, 0, dst, value >> 16);
        imm(ori, dst, dst, value & 0xffff);
    };
    enum Condition { zero = 2, always = 5, nonzero = 10 };
    const auto branch = [&](std::size_t at, Condition condition, std::size_t target) {
        const auto distance = static_cast<int>(target) - static_cast<int>(at);
        assert(distance >= -256 && distance <= 254 && distance % 2 == 0);
        word(at, 0x8000 | (condition << 9) | (distance & 0x1ff));
    };
    const auto write = [&](Instruction store, unsigned base, std::uint16_t offset, std::uint16_t value) {
        imm(ori, 0, 1, value);
        imm(store, base, 1, offset);
    };
    constexpr unsigned vip = 5, audio = 6, pad = 7, frame = 8, work_ram = 10;
    load(vip, 0x0005f800);
    write(st_h, vip, 0x22, 1); // Reset and disable display while preparing pixels.
    write(st_h, vip, 0x02, 0); // Keep VIP interrupts masked. Poll frame start.
    load(work_ram, 0x05000000);
    load(1, 0x4e515642); // Original fixture marker in the emulator's work RAM.
    imm(st_w, work_ram, 1, 0);
    load(frame, 0);
    load(2, 0);
    load(3, 0x10000);
    for (unsigned band = 1; band <= 4; ++band) {
        const auto shade = band % 4;
        load(1, shade * 0x55555555u);
        load(4, 96 * 64 / 4); // 96 columns at 64 bytes per column, four bytes per store.
        const auto fill = pc;
        imm(st_w, 2, 1, 0);
        imm(st_w, 3, 1, 0);
        op(add_i, 4, 2);
        op(add_i, 4, 3);
        op(add_i, 31, 4); // Add signed five-bit -1, setting the zero flag.
        branch(pc, nonzero, fill);
        pc += 2;
    }
    write(st_h, vip, 0x2a, 0); // REST.
    write(st_h, vip, 0x24, 18);
    write(st_h, vip, 0x26, 45);
    write(st_h, vip, 0x28, 15);
    write(st_h, vip, 0x22, 0x0302); // Enable the displays and sync.

    load(audio, 0x01000000);
    write(st_b, audio, 0x580, 1); // Stop channels before writing the wave table.
    for (unsigned i = 0; i < 32; ++i)
        write(st_b, audio, i * 4, i < 16 ? 0 : 63);
    write(st_b, audio, 0x404, 0x86); // Channel 1 stereo levels.
    write(st_b, audio, 0x408, 0x9a);
    write(st_b, audio, 0x40c, 0x06); // 11-bit frequency for an approximately 436 Hz tone.
    write(st_b, audio, 0x410, 0xf0); // Constant envelope.
    write(st_b, audio, 0x418, 0); // Wave table 0.
    write(st_b, audio, 0x400, 0x80); // Start continuous output.

    load(pad, 0x02000000);
    const auto wait_frame = pc;
    imm(ld_h, vip, 1, 0x00);
    imm(andi, 1, 1, 0x10); // Wait for FRAMESTART.
    branch(pc, zero, wait_frame);
    pc += 2;
    write(st_h, vip, 0x04, 0x10);
    op(add_i, 1, frame);
    imm(st_w, work_ram, frame, 4);
    imm(andi, frame, 1, 8);
    const auto dim = pc;
    emit(0);
    write(st_h, vip, 0x28, 43);
    const auto animate_done = pc;
    emit(0);
    branch(dim, zero, pc);
    write(st_h, vip, 0x28, 15);
    branch(animate_done, always, pc);

    write(st_b, pad, 0x28, 0x84); // Start a serial pad read with its interrupt inhibited.
    const auto pad_busy = pc;
    imm(ld_b, pad, 1, 0x28);
    imm(andi, 1, 1, 2);
    branch(pc, nonzero, pad_busy);
    pc += 2;
    imm(ld_b, pad, 9, 0x10);
    imm(andi, 9, 9, 0xff);
    imm(st_w, work_ram, 9, 8);
    const auto input_band = [&](std::uint16_t mask, std::uint16_t brightness,
                                std::uint16_t normal, std::uint16_t pressed) {
        imm(andi, 9, 1, mask);
        const auto idle = pc;
        emit(0);
        write(st_h, vip, brightness, pressed);
        const auto done = pc;
        emit(0);
        branch(idle, zero, pc);
        write(st_h, vip, brightness, normal);
        branch(done, always, pc);
    };
    input_band(0x04, 0x26, 45, 73); // A.
    input_band(0x80, 0x24, 18, 34); // Right direction on the right pad.
    branch(pc, always, wait_frame);

    const auto header = rom.size() - 0x220;
    constexpr std::string_view title = "NIGHTSHADE VB TEST";
    std::copy(title.begin(), title.end(), rom.begin() + header);
    const auto reset = rom.size() - 0x10;
    const auto target = (static_cast<std::uint32_t>(-static_cast<int>(reset))) & 0x03ffffff;
    word(reset, 0xa800 | (target >> 16)); // JR to the cartridge program through the ROM mirror.
    word(reset + 2, target & 0xffff);
    return rom;
}

} // namespace Nightshade::Retro::Test
