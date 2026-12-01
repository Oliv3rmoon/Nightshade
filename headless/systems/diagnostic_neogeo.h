// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "miniz/miniz.h"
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
inline constexpr std::size_t kNeoGeoWorkRamSize = 0x10000;
inline constexpr std::size_t kNeoGeoMarker = 0x3e00, kNeoGeoPad1 = 0x3e04, kNeoGeoPad2 = 0x3e06;
inline constexpr std::size_t kNeoGeoState = 0x3e08;
inline constexpr std::uint16_t kNeoGeoPadReleased = 0x10, kNeoGeoPadPressed = 0;
inline constexpr std::uint16_t kNeoGeoMarkerFirst = 0x4e47, kNeoGeoMarkerSecond = 0x4145; // "NGAE"

// Geolith exposes work RAM as big-endian 68000 bytes.
inline std::uint16_t NeoGeoWorkWord(const void* ram, std::size_t offset) {
    const auto* bytes = static_cast<const std::uint8_t*>(ram) + offset;
    return static_cast<std::uint16_t>((bytes[0] << 8) | bytes[1]);
}

inline void SetNeoGeoWorkWord(void* ram, std::size_t offset, std::uint16_t word) {
    auto* bytes = static_cast<std::uint8_t*>(ram) + offset;
    bytes[0] = static_cast<std::uint8_t>(word >> 8);
    bytes[1] = static_cast<std::uint8_t>(word);
}

namespace NeoGeoFixture {
inline constexpr std::size_t kHeader = 4096;
inline constexpr std::array<std::size_t, 6> kSizes{0x100000, 0x20000, 0x20000, 0x80000, 0, 0x100000};
inline constexpr std::uint32_t kRam = 0x100000, kStack = 0x10f300, kCartEntry = 0x200;
inline constexpr std::uint16_t kProductId = 0x7f3e;

inline void BigWord(std::span<std::uint8_t> bytes, std::size_t offset, std::uint16_t word) {
    bytes[offset] = static_cast<std::uint8_t>(word >> 8);
    bytes[offset + 1] = static_cast<std::uint8_t>(word);
}

inline void LittleLong(std::span<std::uint8_t> bytes, std::size_t offset, std::uint32_t word) {
    for (unsigned i = 0; i < 4; ++i) bytes[offset + i] = static_cast<std::uint8_t>(word >> (i * 8));
}

inline void EncodeProgramRom(std::span<std::uint8_t> bytes) {
    // AES BIOS archives and .neo P ROMs store the low byte of each 68000 word first.
    for (std::size_t i = 0; i < bytes.size(); i += 2) std::swap(bytes[i], bytes[i + 1]);
}

struct Program {
    std::span<std::uint8_t> rom;
    std::size_t pos = kCartEntry;

    void Word(std::uint16_t value) { BigWord(rom, pos, value); pos += 2; }
    void Long(std::uint32_t value) { Word(static_cast<std::uint16_t>(value >> 16)); Word(static_cast<std::uint16_t>(value)); }
    void WriteByte(std::uint32_t address, std::uint8_t value) { Word(0x13fc); Word(value); Long(address); }
    void WriteWord(std::uint32_t address, std::uint16_t value) { Word(0x33fc); Word(value); Long(address); }
    void ReadByte(std::uint32_t address) { Word(0x7000); Word(0x1039); Long(address); } // MOVE.B (address).L,D0
    void ReadWord(std::uint32_t address) { Word(0x3039); Long(address); } // MOVE.W (address).L,D0
    void StoreD0(std::uint32_t address) { Word(0x33c0); Long(address); } // MOVE.W D0,(address).L
    void Mask(std::uint16_t value) { Word(0x0240); Word(value); } // ANDI.W #value,D0
    std::size_t Branch(std::uint16_t opcode) {
        Word(opcode);
        const auto displacement = pos;
        Word(0);
        return displacement;
    }
    void Target(std::size_t displacement, std::size_t target) {
        const auto rel = static_cast<std::ptrdiff_t>(target) - static_cast<std::ptrdiff_t>(displacement);
        assert(rel >= -32768 && rel <= 32767);
        BigWord(rom, displacement, static_cast<std::uint16_t>(rel));
    }
    void Goto(std::size_t target) { Target(Branch(0x6000), target); }
    void ResetVectors(std::uint32_t entry) {
        const auto saved = pos;
        pos = 0;
        Long(kStack);
        while (pos < 0x80) Long(entry);
        pos = saved;
    }
};

inline constexpr std::uint16_t Color(unsigned r, unsigned g, unsigned b) {
    return 0x8000 | ((r & 1) << 14) | ((g & 1) << 13) | ((b & 1) << 12)
        | ((r >> 1) << 8) | ((g >> 1) << 4) | (b >> 1);
}

inline void DrawPanels(Program& cpu, std::span<std::uint8_t> tiles) {
    // FIX tile zero is transparent. Tile one shows palette entry one in every pixel.
    std::fill_n(tiles.begin() + 32, 32, 0x11);
    constexpr std::size_t map = 0x2000;
    for (unsigned column = 0; column < 40; ++column) {
        for (unsigned row = 0; row < 32; ++row) {
            const bool left = column >= 5 && column <= 17;
            const bool right = column >= 22 && column <= 34;
            if (!(left || right) || row < 8 || row > 21) continue;
            const auto palette = row == 8 || row == 21 ? 0 : left ? 1 : 2;
            BigWord(cpu.rom, map + 2 * (column * 32 + row), static_cast<std::uint16_t>(palette << 12 | 1));
        }
    }
    cpu.WriteWord(0x3c0000, 0x7000); // FIX tile map address
    cpu.WriteWord(0x3c0004, 1); // advance one word after each VRAM write
    cpu.Word(0x41f9); cpu.Long(map); // LEA (map).L,A0
    cpu.Word(0x43f9); cpu.Long(0x3c0002); // LEA (VRAM data).L,A1
    cpu.Word(0x303c); cpu.Word(40 * 32 - 1); // MOVE.W #map_words-1,D0
    const auto copy = cpu.pos;
    cpu.Word(0x3298); // MOVE.W (A0)+,(A1)
    cpu.Target(cpu.Branch(0x51c8), copy); // DBF D0,copy
}
} // namespace NeoGeoFixture

inline std::vector<std::uint8_t> DiagnosticNeoGeo() {
    using namespace NeoGeoFixture;
    std::size_t total = kHeader;
    for (auto size : kSizes) total += size;
    std::vector<std::uint8_t> cart(total);
    std::copy_n("NEO\x01", 4, cart.begin());
    for (std::size_t i = 0; i < kSizes.size(); ++i) LittleLong(cart, 4 + 4 * i, static_cast<std::uint32_t>(kSizes[i]));
    LittleLong(cart, 28, 2026);
    LittleLong(cart, 40, kProductId);
    constexpr std::string_view name = "Tile Beacon", maker = "Nightshade";
    std::copy(name.begin(), name.end(), cart.begin() + 44);
    std::copy(maker.begin(), maker.end(), cart.begin() + 77);
    auto bytes = std::span(cart);
    auto program = bytes.subspan(kHeader, kSizes[0]);
    auto tiles = bytes.subspan(kHeader + kSizes[0], kSizes[1]);
    auto sound = bytes.subspan(kHeader + kSizes[0] + kSizes[1], kSizes[2]);
    // Original idle Z80 program. The panel diagnostic has no audio requirement.
    sound[0] = 0xf3; // DI
    sound[1] = 0x76; // HALT
    sound[2] = 0x18; sound[3] = 0xfd; // JR back to HALT

    Program cpu{program};
    cpu.ResetVectors(kCartEntry);
    std::copy_n("NEO-GEO", 7, program.begin() + 0x100);
    BigWord(program, 0x108, kProductId);
    cpu.Word(0x46fc); cpu.Word(0x2700); // mask interrupts while polling the raster
    cpu.WriteByte(0x300001, 0); // service the hardware watchdog
    cpu.WriteByte(0x3a0001, 0); // normal palette brightness
    cpu.WriteByte(0x3a001f, 0); // palette bank zero
    cpu.WriteWord(0x401ffe, Color(3, 5, 9)); // backdrop palette entry
    cpu.WriteWord(0x400002, Color(21, 24, 25)); // top and bottom borders
    DrawPanels(cpu, tiles);
    cpu.WriteWord(kRam + kNeoGeoMarker, kNeoGeoMarkerFirst);
    cpu.WriteWord(kRam + kNeoGeoMarker + 2, kNeoGeoMarkerSecond);
    cpu.WriteWord(kRam + kNeoGeoState, 0);

    constexpr std::uint16_t raster_mask = 0xff80;
    constexpr std::uint16_t blank_line = (0xf8 + 240) << 7;
    const auto wait_for_line = [&](std::uint16_t branch) {
        const auto check = cpu.pos;
        cpu.ReadWord(0x3c0006);
        cpu.Mask(raster_mask);
        cpu.Word(0x0c40); cpu.Word(blank_line); // CMPI.W #raster,D0
        cpu.Target(cpu.Branch(branch), check);
    };
    const auto controller = [&](std::uint32_t input, std::size_t marker, std::uint32_t palette,
                                std::uint16_t idle, std::uint16_t active) {
        cpu.ReadByte(input);
        cpu.Mask(kNeoGeoPadReleased); // the hardware A button is active-low bit four
        cpu.StoreD0(kRam + marker);
        const auto pressed = cpu.Branch(0x6700);
        cpu.WriteWord(palette, idle);
        const auto next = cpu.Branch(0x6000);
        cpu.Target(pressed, cpu.pos);
        cpu.WriteWord(palette, active);
        cpu.Target(next, cpu.pos);
    };
    const auto poll = cpu.pos;
    cpu.WriteByte(0x300001, 0);
    wait_for_line(0x6700); // leave the preceding sample line if still on it
    wait_for_line(0x6600); // apply new colours during vertical blank
    controller(0x300000, kNeoGeoPad1, 0x400022, Color(31, 4, 5), Color(4, 31, 7));
    controller(0x340000, kNeoGeoPad2, 0x400042, Color(5, 8, 31), Color(31, 26, 4));
    cpu.Goto(poll);
    assert(cpu.pos < 0x2000);
    EncodeProgramRom(program);
    return cart;
}

inline std::array<std::uint8_t, 0x20000> DiagnosticNeoGeoAesBios() {
    using namespace NeoGeoFixture;
    // This authored reset stub starts the diagnostic directly. It has no vendor firmware bytes.
    std::array<std::uint8_t, 0x20000> bytes{};
    Program cpu{bytes};
    cpu.ResetVectors(0xc00000 + kCartEntry);
    cpu.Word(0x46fc); cpu.Word(0x2700);
    cpu.WriteByte(0x300001, 0);
    cpu.WriteByte(0x3a0013, 0); // select cartridge vectors
    cpu.WriteByte(0x3a001b, 0); // select cartridge FIX and Z80 ROM
    cpu.Word(0x4ef9); cpu.Long(kCartEntry); // JMP (cartridge entry).L
    EncodeProgramRom(bytes);
    return bytes;
}

inline std::filesystem::path WriteNeoGeoCartridge(const std::filesystem::path& directory) {
    std::filesystem::create_directories(directory);
    const auto path = directory / "tile-beacon.neo";
    const auto bytes = DiagnosticNeoGeo();
    std::ofstream file(path, std::ios::binary);
    if (!file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size())))
        throw std::runtime_error("Could not write the Neo Geo diagnostic cartridge");
    return path;
}

inline std::filesystem::path WriteNeoGeoAesBios(const std::filesystem::path& directory,
                                              std::uint8_t unused_tail_byte = 0) {
    std::filesystem::create_directories(directory);
    const auto path = directory / "aes.zip";
    auto bios = DiagnosticNeoGeoAesBios();
    bios.back() = unused_tail_byte; // The reset stub uses only the first page of this ROM.
    // Sprites are empty in this FIX-layer diagnostic, so no vertical zoom rows are needed.
    const std::vector<std::uint8_t> zoom(0x20000);
    mz_zip_archive zip{};
    if (!mz_zip_writer_init_file(&zip, path.string().c_str(), 0))
        throw std::runtime_error("Could not open the diagnostic AES firmware archive");
    const bool written = mz_zip_writer_add_mem(&zip, "neo-epo.bin", bios.data(), bios.size(), 6) &&
        mz_zip_writer_add_mem(&zip, "000-lo.lo", zoom.data(), zoom.size(), 6) && mz_zip_writer_finalize_archive(&zip);
    const bool closed = mz_zip_writer_end(&zip);
    if (!written || !closed) throw std::runtime_error("Could not write the diagnostic AES firmware archive");
    return path;
}
} // namespace Nightshade::Retro::Test
