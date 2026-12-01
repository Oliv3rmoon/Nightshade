// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <algorithm>
#include <array>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <span>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace Nightshade::Retro::Test {
inline constexpr std::size_t kDreamcastWorkRamSize = 0x1000000;
inline constexpr std::size_t kDreamcastMarker = 0x20000, kDreamcastPad1 = 0x20004, kDreamcastPad2 = 0x20008;
inline constexpr std::size_t kDreamcastState = 0x2000c;
inline constexpr std::uint32_t kDreamcastMarkerValue = 0x4e534443;
inline constexpr std::uint32_t kDreamcastPadReleased = 4, kDreamcastPadPressed = 0;

// Dreamcast memory is little-endian, regardless of the host test machine.
inline std::uint32_t DreamcastWorkWord(const void* ram, std::size_t offset) {
    const auto* bytes = static_cast<const std::uint8_t*>(ram) + offset;
    std::uint32_t word = 0;
    for (unsigned i = 0; i < 4; ++i) word |= static_cast<std::uint32_t>(bytes[i]) << (8 * i);
    return word;
}
inline void SetDreamcastWorkWord(void* ram, std::size_t offset, std::uint32_t word) {
    auto* bytes = static_cast<std::uint8_t*>(ram) + offset;
    for (unsigned i = 0; i < 4; ++i) bytes[i] = static_cast<std::uint8_t>(word >> (8 * i));
}

namespace DreamcastFixture {
inline constexpr std::uint32_t kEntry = 0x8c010000, kRam = 0xac000000;
inline constexpr std::uint32_t kPvr = 0xa05f8000, kFramebuffer = 0xa5000000;
inline constexpr unsigned kWidth = 640, kHeight = 480, kBandHeight = 176;
inline constexpr unsigned kTop = 32, kBottom = 272;
inline constexpr std::uint32_t kMaple = 0xa05f6c00, kMapleList = 0x23000;
inline constexpr std::array<std::uint32_t, 2> kMapleReplies{0x23080, 0x230c0};

inline void Little(std::span<std::uint8_t> bytes, std::size_t offset, std::uint32_t value, unsigned length) {
    for (unsigned i = 0; i < length; ++i) bytes[offset + i] = static_cast<std::uint8_t>(value >> (8 * i));
}

struct Program {
    struct Reference { std::size_t instruction; std::uint32_t value; };
    std::vector<std::uint8_t> bytes = std::vector<std::uint8_t>(4096);
    std::vector<Reference> references;
    std::size_t position = 0;

    void Emit(std::uint16_t opcode) { Little(bytes, position, opcode, 2); position += 2; }
    void Load(unsigned reg, std::uint32_t value) {
        if (value < 128) {
            Emit(static_cast<std::uint16_t>(0xe000 | (reg << 8) | value)); // MOV #imm,Rn
            return;
        }
        references.push_back({position, value});
        Emit(static_cast<std::uint16_t>(0xd000 | (reg << 8))); // MOV.L @(disp,PC),Rn
    }
    void Read(std::uint32_t address) { Load(1, address); Emit(0x6012); } // MOV.L @R1,R0
    void Store(std::uint32_t address) { Load(1, address); Emit(0x2102); } // MOV.L R0,@R1
    void Write(std::uint32_t address, std::uint32_t value) { Load(0, value); Store(address); }
    void Test(std::uint8_t mask) { Emit(static_cast<std::uint16_t>(0xc800 | mask)); } // TST #mask,R0
    std::size_t Branch(std::uint16_t opcode) {
        const auto at = position;
        Emit(opcode);
        return at;
    }
    void Target(std::size_t at, std::size_t target) {
        const auto words = (static_cast<std::ptrdiff_t>(target) - static_cast<std::ptrdiff_t>(at + 4)) / 2;
        assert(words >= -128 && words <= 127);
        bytes[at] = static_cast<std::uint8_t>(words);
    }
    void Goto(std::size_t target) {
        const auto words = (static_cast<std::ptrdiff_t>(target) - static_cast<std::ptrdiff_t>(position + 4)) / 2;
        assert(words >= -2048 && words <= 2047);
        Emit(static_cast<std::uint16_t>(0xa000 | (words & 0xfff))); // BRA
        Emit(0x0009); // NOP in the delay slot
    }
    void WaitBlank(bool blank) {
        Load(2, 0x2000); // SPG_STATUS vertical sync
        Load(1, kPvr + 0x10c);
        const auto poll = position;
        Emit(0x6012); // MOV.L @R1,R0
        Emit(0x2028); // TST R2,R0
        Target(Branch(blank ? 0x8900 : 0x8b00), poll);
    }
    void Fill(unsigned start_line, unsigned lines, std::uint16_t color) {
        Load(1, kFramebuffer + 2 * kWidth * start_line);
        const auto pixels = static_cast<std::uint32_t>(color);
        Load(2, (pixels << 16) | pixels);
        Load(3, kWidth * lines / 2);
        const auto loop = position;
        Emit(0x2122); // MOV.L R2,@R1, two RGB565 pixels
        Emit(0x7104); // ADD #4,R1
        Emit(0x4310); // DT R3
        Target(Branch(0x8b00), loop);
    }
    void Finish() {
        position = (position + 3) & ~std::size_t{3};
        for (const auto [instruction, value] : references) {
            const auto base = (instruction + 4) & ~std::size_t{3};
            const auto delta = (position - base) / 4;
            assert(position >= base && delta <= 255 && position + 4 <= bytes.size());
            bytes[instruction] = static_cast<std::uint8_t>(delta);
            Little(bytes, position, value, 4);
            position += 4;
        }
        bytes.resize(position);
    }
};

inline constexpr std::uint16_t RGB565(unsigned red, unsigned green, unsigned blue) {
    return static_cast<std::uint16_t>((red << 11) | (green << 5) | blue);
}

inline void PrepareMaple(Program& cpu) {
    // Two ordinary GETCOND requests in one DMA list, with replies in the program's own work RAM.
    for (unsigned port = 0; port < kMapleReplies.size(); ++port) {
        const auto slot = kRam + kMapleList + 16 * port;
        const auto last = port + 1 == kMapleReplies.size() ? 0x80000000u : 0;
        cpu.Write(slot, last | (port << 16) | 1);
        cpu.Write(slot + 4, 0x0c000000 + kMapleReplies[port]);
        cpu.Write(slot + 8, 0x01002009 | (port << 14) | (port << 22)); // controller address and one request word
        cpu.Write(slot + 12, 0x01000000); // controller function
    }
    cpu.Write(kMaple + 0x8c, 0x61554040); // restrict transfers to the first MiB of main RAM
    cpu.Write(kMaple + 0xe8, 1); // little-endian transfers
    cpu.Write(kMaple + 0x10, 0); // software-triggered DMA
    cpu.Write(kMaple + 0x04, 0x0c000000 + kMapleList);
    cpu.Write(kMaple + 0x14, 1); // enable Maple
}

inline std::vector<std::uint8_t> MakeProgram() {
    Program cpu;
    constexpr auto teal = RGB565(4, 51, 27), green = RGB565(5, 55, 6);
    constexpr auto orange = RGB565(31, 25, 4), violet = RGB565(24, 10, 26);
    cpu.Write(kPvr + 0x44, 0); // hold framebuffer output while setting its mode
    cpu.Write(kPvr + 0x50, 0); // framebuffer starts at VRAM zero
    cpu.Write(kPvr + 0x54, 0);
    cpu.Write(kPvr + 0x5c, (1u << 20) | ((kHeight - 1) << 10) | (kWidth / 2 - 1));
    cpu.Write(kPvr + 0xd0, 0x100); // progressive output
    cpu.Write(kPvr + 0xd4, (126u << 16) | 837);
    cpu.Write(kPvr + 0xd8, (524u << 16) | 857); // 640×480 VGA timing
    cpu.Write(kPvr + 0xdc, (36u << 16) | 516);
    cpu.Write(kPvr + 0xe8, 0); // visible output, no horizontal doubling
    cpu.Write(kPvr + 0xec, 172);
    cpu.Write(kPvr + 0xf0, (40u << 16) | 40);
    cpu.Write(kPvr + 0xf4, 0x400);
    cpu.Fill(0, kHeight, RGB565(2, 5, 8));
    cpu.Fill(kTop, kBandHeight, teal);
    cpu.Fill(232, 16, RGB565(15, 43, 23));
    cpu.Fill(kBottom, kBandHeight, orange);
    cpu.Write(kPvr + 0x44, (1u << 23) | (1u << 2) | 1); // RGB565, 27 MHz, enabled
    cpu.Write(kRam + kDreamcastMarker, kDreamcastMarkerValue);
    cpu.Write(kRam + kDreamcastPad1, 0xffffffff);
    cpu.Write(kRam + kDreamcastPad2, 0xffffffff);
    cpu.Write(kRam + kDreamcastState, 0);
    PrepareMaple(cpu);
    cpu.Load(4, kDreamcastPadReleased);
    cpu.Load(5, kDreamcastPadReleased);

    const auto poll = cpu.position;
    cpu.WaitBlank(false);
    cpu.WaitBlank(true);
    cpu.Write(kMaple + 0x18, 1);
    const auto busy = cpu.position;
    cpu.Read(kMaple + 0x18);
    cpu.Test(1);
    cpu.Target(cpu.Branch(0x8b00), busy);
    const auto pad = [&](unsigned port, std::size_t offset, unsigned line, std::uint16_t idle, std::uint16_t held) {
        cpu.Read(kRam + kMapleReplies[port]);
        cpu.Emit(0xc9ff); // AND #0xff,R0, isolate the response command
        cpu.Emit(0x8808); // CMP/EQ #8,R0, only a normal data transfer is a pad reply
        const auto absent = cpu.Branch(0x8b00);
        cpu.Read(kRam + kMapleReplies[port] + 8);
        cpu.Emit(0xc904); // AND #4,R0, the controller's active-low A button
        cpu.Store(kRam + static_cast<std::uint32_t>(offset));
        const auto previous = port + 4;
        cpu.Emit(static_cast<std::uint16_t>(0x3000 | (previous << 4))); // CMP/EQ Rprevious,R0
        const auto unchanged = cpu.Branch(0x8900);
        cpu.Emit(static_cast<std::uint16_t>(0x6003 | (previous << 8))); // MOV R0,Rprevious
        cpu.Test(4);
        const auto pressed = cpu.Branch(0x8900);
        cpu.Fill(line, kBandHeight, idle);
        const auto done = cpu.Branch(0x8900); // the fill's final DT sets T
        cpu.Target(pressed, cpu.position);
        cpu.Fill(line, kBandHeight, held);
        cpu.Target(done, cpu.position);
        cpu.Target(unchanged, cpu.position);
        cpu.Target(absent, cpu.position);
    };
    pad(0, kDreamcastPad1, kTop, teal, green);
    pad(1, kDreamcastPad2, kBottom, orange, violet);
    cpu.Goto(poll);
    cpu.Finish();
    return cpu.bytes;
}
} // namespace DreamcastFixture

inline std::vector<std::uint8_t> DiagnosticDreamcastElf() {
    using namespace DreamcastFixture;
    const auto program = MakeProgram();
    constexpr std::uint32_t program_header = 52, code = 0x100, section_header_size = 40;
    constexpr char names[] = "\0.text\0.shstrtab";
    const auto strings = code + static_cast<std::uint32_t>(program.size());
    const auto sections = (strings + static_cast<std::uint32_t>(sizeof(names)) + 3) & ~3u;
    std::vector<std::uint8_t> elf(sections + 3 * section_header_size);
    const std::array<std::uint8_t, 7> ident{0x7f, 'E', 'L', 'F', 1, 1, 1}; // ELF32, little-endian, current
    std::copy(ident.begin(), ident.end(), elf.begin());
    const auto half = [&](std::size_t at, std::uint16_t value) { Little(elf, at, value, 2); };
    const auto word = [&](std::size_t at, std::uint32_t value) { Little(elf, at, value, 4); };
    half(16, 2); // ET_EXEC
    half(18, 42); // EM_SH
    word(20, 1);
    word(24, kEntry); // also the fixed address Flycast's HLE BIOS uses for ELF boot
    word(28, program_header);
    word(32, sections);
    word(36, 9); // EF_SH4
    half(40, program_header); // ELF header size
    half(42, 32); // program header size
    half(44, 1);
    half(46, section_header_size);
    half(48, 3);
    half(50, 2); // the section-name table

    const auto length = static_cast<std::uint32_t>(program.size());
    const std::array load_segment{1u, code, kEntry, kEntry, length, length, 5u, 0x100u}; // PT_LOAD, R|X
    for (std::size_t i = 0; i < load_segment.size(); ++i) word(program_header + 4 * i, load_segment[i]);
    std::copy(program.begin(), program.end(), elf.begin() + code);
    std::copy_n(names, sizeof(names), elf.begin() + strings);
    const std::array text_section{1u, 1u, 6u, kEntry, code, length, 0u, 0u, 4u, 0u};
    const std::array string_section{7u, 3u, 0u, 0u, strings, static_cast<std::uint32_t>(sizeof(names)), 0u, 0u, 1u, 0u};
    for (std::size_t i = 0; i < text_section.size(); ++i) {
        word(sections + section_header_size + 4 * i, text_section[i]);
        word(sections + 2 * section_header_size + 4 * i, string_section[i]);
    }
    return elf;
}

inline std::filesystem::path WriteDreamcastElf(const std::filesystem::path& directory) {
    std::filesystem::create_directories(directory);
    const auto path = directory / "harbor-lights.elf";
    const auto bytes = DiagnosticDreamcastElf();
    std::ofstream file(path, std::ios::binary);
    if (!file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size())))
        throw std::runtime_error("Could not write the Dreamcast diagnostic ELF");
    return path;
}
} // namespace Nightshade::Retro::Test
