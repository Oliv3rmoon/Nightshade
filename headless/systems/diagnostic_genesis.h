// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <algorithm>
#include <array>
#include <cassert>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string_view>
#include <vector>

namespace Nightshade::Retro::Test {
inline constexpr std::size_t kGenesisMarker = 0x6000, kGenesisPad1 = 0x6004, kGenesisPad2 = 0x6006;
inline constexpr std::size_t kGenesisState = 0x6008, kGenesisSavedAtBoot = 0x600a;
inline constexpr std::size_t kGenesisDiscMarker = 0x6010, kGenesisDiscProgress = 0x6014;
inline constexpr std::size_t kGenesisSave = 0x21, kGenesisSaveSize = 0x2000;
inline constexpr std::uint8_t kGenesisSaveValue = 0x6d;

inline std::uint16_t GenesisWorkWord(const void* work_ram, std::size_t offset) {
    std::uint16_t word;
    std::memcpy(&word, static_cast<const std::uint8_t*>(work_ram) + offset, sizeof(word));
    return word;
}

inline void SetGenesisWorkWord(void* work_ram, std::size_t offset, std::uint16_t word) {
    std::memcpy(static_cast<std::uint8_t*>(work_ram) + offset, &word, sizeof(word));
}

namespace GenesisFixture {
inline void Big(std::vector<std::uint8_t>& bytes, std::size_t at, std::uint32_t number, unsigned width) {
    while (width > 0) {
        bytes[at + --width] = static_cast<std::uint8_t>(number);
        number >>= 8;
    }
}

struct Program {
    std::vector<std::uint8_t>& rom;
    std::size_t offset = 0x200;
    void Word(std::uint16_t value) { Big(rom, offset, value, 2); offset += 2; }
    void Long(std::uint32_t value) { Big(rom, offset, value, 4); offset += 4; }
    void StoreByte(std::uint32_t address, std::uint8_t value) {
        Word(0x13fc); Word(value); Long(address); // MOVE.B #value,(address).L
    }
    void StoreWord(std::uint32_t address, std::uint16_t value) {
        Word(0x33fc); Word(value); Long(address); // MOVE.W #value,(address).L
    }
    void StoreLong(std::uint32_t address, std::uint32_t value) {
        Word(0x23fc); Long(value); Long(address); // MOVE.L #value,(address).L
    }
    void ReadByte(std::uint32_t address) {
        Word(0x7000); // MOVEQ #0,D0
        Word(0x1039); Long(address); // MOVE.B (address).L,D0
    }
    void ReadWord(std::uint32_t address) { Word(0x3039); Long(address); } // MOVE.W (address).L,D0
    void SaveWord(std::uint32_t address) { Word(0x33c0); Long(address); } // MOVE.W D0,(address).L
    void SaveByte(std::uint32_t address) { Word(0x13c0); Long(address); } // MOVE.B D0,(address).L
    void MaskWord(std::uint16_t mask) { Word(0x0240); Word(mask); } // ANDI.W #mask,D0
    void CompareWord(std::uint16_t word) { Word(0x0c40); Word(word); } // CMPI.W #word,D0
    std::size_t Branch(std::uint16_t opcode) {
        const auto branch = offset;
        Word(opcode); Word(0);
        return branch;
    }
    void BranchTo(std::size_t branch, std::size_t target) {
        const auto distance = static_cast<std::ptrdiff_t>(target) - static_cast<std::ptrdiff_t>(branch + 2);
        assert(distance >= -32768 && distance <= 32767);
        Big(rom, branch + 2, static_cast<std::uint16_t>(distance), 2);
    }
    void Goto(std::size_t target) { BranchTo(Branch(0x6000), target); }
    void Register(unsigned id, std::uint8_t value) { StoreWord(0xc00004, 0x8000 | (id << 8) | value); }
    void Vram(std::uint16_t address) {
        StoreLong(0xc00004, 0x40000000 | (std::uint32_t(address & 0x3fff) << 16) | (address >> 14));
    }
    void Color(unsigned index, std::uint16_t color) {
        StoreLong(0xc00004, 0xc0000000 | (index << 17));
        StoreWord(0xc00000, color);
    }
    void WaitVerticalBlank(bool blank) {
        const auto check = offset;
        Word(0x3039); Long(0xc00004); // MOVE.W (VDP status).L,D0
        Word(0x0240); Word(0x0008); // ANDI.W #VBlank,D0
        BranchTo(Branch(blank ? 0x6700 : 0x6600), check);
    }
    void CopyWords(std::uint32_t address, std::uint32_t data, unsigned words) {
        Word(0x41f9); Long(data); // LEA (table).L,A0
        Word(0x43f9); Long(address); // LEA (destination).L,A1
        Word(0x303c); Word(words - 1); // MOVE.W #words-1,D0
        const auto copy = offset;
        Word(0x32d8); // MOVE.W (A0)+,(A1)+
        BranchTo(Branch(0x51c8), copy); // DBF D0,copy
    }
    void DrawTable(std::uint16_t address, std::uint32_t data, unsigned words) {
        Vram(address);
        Word(0x41f9); Long(data);
        Word(0x43f9); Long(0xc00000);
        Word(0x303c); Word(words - 1);
        const auto copy = offset;
        Word(0x3298); // stream successive words to a single VDP data port
        BranchTo(Branch(0x51c8), copy);
    }
    void ClearTable(std::uint16_t address, unsigned words) {
        Vram(address);
        Word(0x43f9); Long(0xc00000);
        Word(0x7200); // MOVEQ #0,D1
        Word(0x303c); Word(words - 1);
        const auto clear = offset;
        Word(0x3281); // MOVE.W D1,(A1)
        BranchTo(Branch(0x51c8), clear);
    }
};

inline void Write(const std::filesystem::path& path, const std::vector<std::uint8_t>& bytes) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream file(path, std::ios::binary);
    file.write(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    assert(file.good());
}

inline std::vector<std::uint8_t> DriveProgram() {
    // An original Sega CD sub-CPU diagnostic. It sends normal drive commands
    // and reads its own fixture's MODE1 payload through the CD controller.
    std::vector<std::uint8_t> code(0x1000);
    Big(code, 0, 0x07fff0, 4);
    for (std::size_t vector = 4; vector < 0x100; vector += 4) Big(code, vector, 0x200, 4);
    Program sub{code};
    constexpr std::uint32_t io = 0xff8000, cdc = io + 4, cdc_reg = io + 6;
    const auto command = [&](std::array<std::uint8_t, 9> nibbles) {
        unsigned sum = 0;
        for (const auto digit : nibbles) sum += digit;
        for (unsigned i = 0; i < 4; ++i) sub.StoreWord(io + 0x42 + 2 * i, nibbles[2 * i] << 8 | nibbles[2 * i + 1]);
        sub.StoreWord(io + 0x4a, nibbles[8] << 8 | (~sum & 15));
    };
    const auto config = [&](unsigned selector, std::uint8_t value) {
        sub.StoreByte(cdc + 1, selector);
        sub.StoreByte(cdc_reg + 1, value);
    };
    sub.Word(0x46fc); sub.Word(0x2700);
    sub.StoreWord(io + 0x24, 0x1001);
    sub.StoreWord(io + 0x36, 0x0004); // enable CDD controller communications
    command({2, 0, 0, 4, 0, 0, 0, 0, 0}); // report the disc table of contents
    const auto toc = sub.offset;
    sub.ReadWord(io + 0x38);
    sub.MaskWord(0x0f0f);
    sub.SaveWord(io + 0x26);
    sub.CompareWord(0x0904); // drive replied with the table of contents
    sub.BranchTo(sub.Branch(0x6600), toc);
    sub.ReadWord(io + 0x36);
    sub.MaskWord(2); // wait until all status nibbles have arrived
    sub.BranchTo(sub.Branch(0x6600), toc);
    sub.ReadWord(io + 0x3a);
    sub.SaveWord(io + 0x26);
    sub.ReadWord(io + 0x3c);
    sub.SaveWord(io + 0x28);
    sub.StoreWord(io + 0x24, 0x1002);
    sub.StoreWord(cdc, 0x0300); // route the transfer to the sub-CPU host data port
    config(1, 0x02); // data transfer output enable
    config(10, 0x84); // sector decode and write ring buffer
    config(11, 0xe0); // sync detection and descrambling
    command({3, 0, 0, 0, 0, 2, 0, 8, 0}); // begin READ at 00:02:08 in the diagnostic data track
    const auto sector = sub.offset;
    sub.StoreByte(cdc + 1, 1);
    sub.ReadByte(cdc_reg + 1);
    sub.MaskWord(0x0020);
    sub.BranchTo(sub.Branch(0x6600), sector);
    sub.StoreByte(cdc + 1, 7);
    sub.ReadByte(cdc_reg + 1);
    sub.CompareWord(1);
    sub.BranchTo(sub.Branch(0x6600), sector); // wait for a decoded Mode 1 header
    sub.StoreWord(io + 0x24, 0x1003);
    sub.StoreByte(cdc + 1, 8);
    sub.ReadByte(cdc_reg + 1); // ring-buffer low pointer
    sub.Word(0x0600); sub.Word(4); // ADDI.B #4,D0, past the Mode 1 header
    const auto high_carry = sub.Branch(0x6500);
    sub.Word(0x7200); // MOVEQ #0,D1, no carry to the high byte
    const auto carry_ready = sub.Branch(0x6000);
    sub.BranchTo(high_carry, sub.offset);
    sub.Word(0x7201); // MOVEQ #1,D1
    sub.BranchTo(carry_ready, sub.offset);
    sub.StoreByte(cdc + 1, 4);
    sub.SaveByte(cdc_reg + 1);
    sub.StoreByte(cdc + 1, 9);
    sub.ReadByte(cdc_reg + 1);
    sub.Word(0xd001); // ADD.B D1,D0
    sub.StoreByte(cdc + 1, 5);
    sub.SaveByte(cdc_reg + 1);
    config(2, 3); // four transfer bytes
    config(3, 0);
    config(6, 0); // trigger the transfer
    for (unsigned i = 0; i < 2; ++i) {
        const auto ready = sub.offset;
        sub.ReadWord(cdc);
        sub.MaskWord(0x4000);
        sub.BranchTo(sub.Branch(0x6700), ready);
        sub.ReadWord(io + 0x08);
        sub.SaveWord(io + 0x20 + 2 * i);
    }
    sub.StoreWord(io + 0x24, 0x1004);
    const auto battery = sub.offset;
    sub.ReadWord(io + 0x10);
    sub.CompareWord(0x0091);
    sub.BranchTo(sub.Branch(0x6600), battery);
    sub.StoreByte(0xfe0043, kGenesisSaveValue); // internal BRAM byte $21 on the odd bus
    const auto done = sub.offset;
    sub.Goto(done);
    assert(sub.offset < code.size());
    code.resize(sub.offset);
    return code;
}
} // namespace GenesisFixture

inline std::vector<std::uint8_t> DiagnosticGenesis(bool optical = false) {
    using namespace GenesisFixture;
    constexpr std::uint32_t ram = 0xff0000, battery = 0x200000 + kGenesisSave;
    constexpr std::size_t palette_tiles = 0x2000, name_table = 0x2200;
    constexpr unsigned cells = 64 * 32;
    std::vector<std::uint8_t> rom(optical ? 0x20000 : 0x10000);
    Program cpu{rom};
    Big(rom, 0, 0xfffffc, 4); // supervisor stack
    for (std::size_t vector = 4; vector < 0x100; vector += 4) Big(rom, vector, 0x200, 4);
    std::fill(rom.begin() + 0x100, rom.begin() + 0x200, ' ');
    const auto text = [&](unsigned at, std::string_view field) { std::copy(field.begin(), field.end(), rom.begin() + at); };
    text(0x100, "SEGA MEGA DRIVE ");
    text(0x120, "NIGHTSHADE DUAL SURVEY");
    text(0x150, "NIGHTSHADE DUAL SURVEY");
    text(0x180, "GM NS001000-00");
    text(0x190, "J"); // standard joypads
    Big(rom, 0x1a0, 0, 4);
    Big(rom, 0x1a4, rom.size() - 1, 4);
    Big(rom, 0x1a8, 0xff0000, 4);
    Big(rom, 0x1ac, 0xffffff, 4);
    text(0x1b0, "RA");
    Big(rom, 0x1b2, 0xf820, 2); // battery RAM on odd addresses
    Big(rom, 0x1b4, 0x200001, 4);
    Big(rom, 0x1b8, 0x200000 + kGenesisSaveSize - 1, 4);
    text(0x1f0, "U");

    cpu.Word(0x46fc); cpu.Word(0x2700); // mask interrupts while polling the VDP
    cpu.ReadByte(0xa10001);
    cpu.Word(0x0200); cpu.Word(0x000f);
    const auto no_tmss = cpu.Branch(0x6700);
    cpu.StoreLong(0xa14000, 0x53454741); // ordinary hardware TMSS initialization
    cpu.BranchTo(no_tmss, cpu.offset);
    cpu.StoreWord(0xa11100, 0x0100); // hold the Z80 bus during this 68000-only diagnostic
    if (optical) {
        constexpr std::size_t sub_source = 0x8000;
        const auto drive = DriveProgram();
        std::copy(drive.begin(), drive.end(), rom.begin() + sub_source);
        cpu.StoreWord(0xa12000, 0x0002); // hold the sub CPU and request its program RAM bus
        cpu.StoreWord(0xa12002, 0);
        cpu.CopyWords(0x020000, sub_source, drive.size() / 2);
        cpu.StoreWord(0xa12000, 0x0001); // release reset and relinquish the bus
    } else {
        cpu.StoreByte(0xa130f1, 0x01);
        cpu.ReadByte(battery);
        cpu.SaveWord(ram + kGenesisSavedAtBoot);
    }
    cpu.StoreLong(ram + kGenesisMarker, 0x4e534d44);
    cpu.StoreWord(ram + kGenesisState, 0);
    for (std::uint32_t pad : {0xa10003, 0xa10005}) {
        cpu.StoreByte(pad + 6, 0x40); // drive TH as output
        cpu.StoreByte(pad, 0); // TH low, A is the active-low bit 4
    }

    constexpr std::array<std::uint8_t, 24> registers{
        0x04, 0x04, 0x30, 0x2c, 0x07, 0x50, 0, 0, 0, 0, 0xff, 0, 0x81, 0x27, 0, 2, 1, 0, 0, 0, 0, 0, 0, 0};
    for (unsigned index = 0; index < registers.size(); ++index) cpu.Register(index, registers[index]);
    cpu.Color(0, 0x0200); // backdrop navy
    cpu.Color(1, 0x0422); // blue-gray field
    cpu.Color(2, 0x000e); // left panel, red at rest
    cpu.Color(3, 0x0e00); // right panel, blue at rest
    cpu.Color(4, 0x008c); // gold rails
    cpu.Color(5, 0x0640); // vertical divider
    cpu.DrawTable(0, palette_tiles, 6 * 16);
    cpu.DrawTable(0xc000, name_table, cells);
    cpu.ClearTable(0xe000, cells);
    cpu.ClearTable(0xa000, 4); // no visible sprites
    cpu.ClearTable(0x9c00, 2); // horizontal scroll for both planes
    cpu.StoreLong(0xc00004, 0x40000010); // write VSRAM
    cpu.StoreLong(0xc00000, 0);
    cpu.Register(1, 0x44); // display on, mode 5

    for (const std::uint8_t value : {0x83, 0x12, 0x94, 0xbf, 0xdf, 0xff}) cpu.StoreByte(0xc00011, value);
    const auto poll = cpu.offset;
    cpu.WaitVerticalBlank(false);
    cpu.WaitVerticalBlank(true);
    const auto pad = [&](std::uint32_t port, std::size_t work, unsigned color, std::uint16_t idle,
                         std::uint16_t pressed, bool save) {
        cpu.ReadByte(port);
        cpu.Word(0x0200); cpu.Word(0x0010); // isolate the A button
        cpu.SaveWord(ram + work);
        const auto held = cpu.Branch(0x6700);
        cpu.Color(color, idle);
        const auto next = cpu.Branch(0x6000);
        cpu.BranchTo(held, cpu.offset);
        cpu.Color(color, pressed);
        if (save) {
            if (optical) cpu.StoreWord(0xa12010, 0x0091); // request the diagnostic's BRAM write
            else cpu.StoreByte(battery, kGenesisSaveValue);
        }
        cpu.BranchTo(next, cpu.offset);
    };
    pad(0xa10003, kGenesisPad1, 2, 0x000e, 0x00e0, true);
    pad(0xa10005, kGenesisPad2, 3, 0x0e00, 0x00ee, false);
    if (optical) {
        for (unsigned i = 0; i < 5; ++i) {
            cpu.ReadWord(0xa12020 + 2 * i);
            cpu.SaveWord(ram + kGenesisDiscMarker + 2 * i);
        }
    }
    cpu.Goto(poll);
    assert(cpu.offset < palette_tiles);

    for (unsigned tile = 0; tile < 6; ++tile) {
        for (unsigned row = 0; row < 8; ++row) {
            const auto packed = std::uint8_t(tile << 4 | tile);
            std::fill_n(rom.begin() + palette_tiles + tile * 32 + row * 4, 4, packed);
        }
    }
    for (unsigned y = 0; y < 32; ++y) {
        for (unsigned x = 0; x < 64; ++x) {
            unsigned tile = (x == 19 || x == 20) ? 5 : 1;
            if (y >= 6 && y <= 21) {
                if (x >= 4 && x <= 16) tile = (y == 6 || y == 21) ? 4 : 2;
                if (x >= 23 && x <= 35) tile = (y == 6 || y == 21) ? 4 : 3;
            }
            Big(rom, name_table + 2 * (y * 64 + x), tile, 2);
        }
    }
    std::uint16_t checksum = 0;
    for (std::size_t i = 0x200; i < rom.size(); i += 2)
        checksum += (std::uint16_t(rom[i]) << 8) | rom[i + 1];
    Big(rom, 0x18e, checksum, 2);
    return rom;
}

inline std::filesystem::path WriteGenesisDisc(const std::filesystem::path& directory) {
    std::vector<std::uint8_t> track(96 * 2048);
    constexpr std::string_view marker = "NQCD";
    for (unsigned sector = 0; sector < 96; ++sector)
        std::copy(marker.begin(), marker.end(), track.begin() + sector * 2048);
    constexpr std::string_view disc_header = "SEGADISCSYSTEM";
    std::copy(disc_header.begin(), disc_header.end(), track.begin());
    track[0x1f0] = 'U';
    GenesisFixture::Write(directory / "dual-survey-data.bin", track);
    GenesisFixture::Write(directory / "dual-survey-audio.bin", std::vector<std::uint8_t>(75 * 2352));
    const auto path = directory / "dual-survey.cue";
    std::ofstream cue(path, std::ios::binary);
    cue << "FILE \"dual-survey-data.bin\" BINARY\n  TRACK 01 MODE1/2048\n    INDEX 01 00:00:00\n"
           "FILE \"dual-survey-audio.bin\" BINARY\n  TRACK 02 AUDIO\n    INDEX 01 00:00:00\n";
    assert(cue.good());
    return path;
}

inline std::vector<std::uint8_t> GenesisSmd(const std::vector<std::uint8_t>& rom) {
    constexpr std::size_t header = 512, block = 16384, half = block / 2;
    assert(rom.size() % block == 0 && rom.size() / block <= 255);
    std::vector<std::uint8_t> smd(header + rom.size());
    smd[0] = static_cast<std::uint8_t>(rom.size() / block);
    smd[1] = 0x03;
    smd[8] = 0xaa;
    smd[9] = 0xbb;
    for (std::size_t start = 0; start < rom.size(); start += block) {
        for (std::size_t i = 0; i < half; ++i) {
            smd[header + start + i] = rom[start + 2 * i + 1];
            smd[header + start + half + i] = rom[start + 2 * i];
        }
    }
    return smd;
}
} // namespace Nightshade::Retro::Test
