// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <algorithm>
#include <array>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <span>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace Nightshade::Retro::Test {
inline constexpr std::size_t kSaturnWorkRamSize = 0x200000, kSaturnBramSize = 0x8000;
inline constexpr std::size_t kSaturnMarker = 0x3000, kSaturnDiscProgress = 0x3004;
inline constexpr std::size_t kSaturnPad1 = 0x3006, kSaturnPad2 = 0x3008, kSaturnState = 0x300a;
inline constexpr std::size_t kSaturnSavedAtBoot = 0x300c, kSaturnToc = 0x3010;
inline constexpr std::size_t kSaturnSaveByte = 0x200;
inline constexpr std::uint8_t kSaturnSaveValue = 0x6d;
inline constexpr std::uint16_t kSaturnDataFad = 150, kSaturnAudioFad = 246;

// Beetle Saturn's exposed work memory stores machine words in host byte order.
inline std::uint16_t SaturnWorkWord(const void* ram, std::size_t offset) {
    std::uint16_t value;
    std::memcpy(&value, static_cast<const std::uint8_t*>(ram) + offset, sizeof(value));
    return value;
}
inline void SetSaturnWorkWord(void* ram, std::size_t offset, std::uint16_t value) {
    std::memcpy(static_cast<std::uint8_t*>(ram) + offset, &value, sizeof(value));
}

namespace SaturnFixture {
inline constexpr std::uint32_t kWork = 0x00200000, kBram = 0x00180001 + 2 * kSaturnSaveByte;
inline constexpr std::uint32_t kVdp2 = 0x05f80000, kBackTable = 0x05e02000;
inline constexpr std::uint32_t kCd = 0x05890000, kCdData = 0x05898000, kHirq = kCd + 8;
inline constexpr unsigned kPanelLines = 112, kAudioSectors = 150;

inline void BigWord(std::span<std::uint8_t> bytes, std::size_t at, std::uint16_t value) {
    bytes[at] = static_cast<std::uint8_t>(value >> 8);
    bytes[at + 1] = static_cast<std::uint8_t>(value);
}
inline void BigLong(std::span<std::uint8_t> bytes, std::size_t at, std::uint32_t value) {
    BigWord(bytes, at, static_cast<std::uint16_t>(value >> 16));
    BigWord(bytes, at + 2, static_cast<std::uint16_t>(value));
}

struct Program {
    struct Literal { std::size_t instruction; std::uint32_t value; };
    std::span<std::uint8_t> rom;
    std::vector<Literal> literals;
    std::size_t position = 0x400;

    void Word(std::uint16_t value) { BigWord(rom, position, value); position += 2; }
    void Load(unsigned reg, std::uint32_t value) {
        if (value <= 127) {
            Word(static_cast<std::uint16_t>(0xe000 | (reg << 8) | value)); // MOV #imm,Rn
            return;
        }
        literals.push_back({position, value});
        Word(static_cast<std::uint16_t>(0xd000 | (reg << 8))); // MOV.L @(disp,PC),Rn
    }
    void Finish() {
        position = (position + 3) & ~std::size_t{3};
        for (const auto [instruction, value] : literals) {
            const auto base = (instruction + 4) & ~std::size_t{3};
            const auto displacement = (position - base) / 4;
            assert(position >= base && displacement <= 255);
            rom[instruction + 1] = static_cast<std::uint8_t>(displacement);
            BigLong(rom, position, value);
            position += 4;
        }
    }
    void ReadByte(std::uint32_t address) { Load(1, address); Word(0x6010); } // MOV.B @R1,R0
    void ReadWord(std::uint32_t address) { Load(1, address); Word(0x6011); } // MOV.W @R1,R0
    void StoreWord(std::uint32_t address) { Load(1, address); Word(0x2101); } // MOV.W R0,@R1
    void WriteByte(std::uint32_t address, std::uint8_t value) { Load(0, value); Load(1, address); Word(0x2100); }
    void WriteWord(std::uint32_t address, std::uint16_t value) { Load(0, value); StoreWord(address); }
    void Test(std::uint8_t mask) { Word(static_cast<std::uint16_t>(0xc800 | mask)); } // TST #mask,R0
    std::size_t Branch(std::uint16_t opcode) {
        const auto at = position;
        Word(opcode);
        return at;
    }
    void Target(std::size_t at, std::size_t target) {
        const auto words = (static_cast<std::ptrdiff_t>(target) - static_cast<std::ptrdiff_t>(at + 4)) / 2;
        assert(words >= -128 && words <= 127);
        rom[at + 1] = static_cast<std::uint8_t>(words);
    }
    void Goto(std::size_t target) {
        const auto words = (static_cast<std::ptrdiff_t>(target) - static_cast<std::ptrdiff_t>(position + 4)) / 2;
        assert(words >= -2048 && words <= 2047);
        Word(static_cast<std::uint16_t>(0xa000 | (words & 0xfff))); // BRA
        Word(0x0009); // delay slot NOP
    }
    void WaitBit(std::uint32_t address, std::uint8_t mask, bool set = true) {
        const auto read = position;
        ReadWord(address);
        Test(mask);
        Target(Branch(set ? 0x8900 : 0x8b00), read);
    }
    void FillBand(std::uint32_t address, std::uint16_t color) {
        Load(1, address);
        Load(2, color);
        Load(3, kPanelLines);
        const auto row = position;
        Word(0x2121); // MOV.W R2,@R1
        Word(0x7102); // ADD #2,R1
        Word(0x4310); // DT R3
        Target(Branch(0x8b00), row);
    }
};

inline constexpr std::uint16_t Color(unsigned red, unsigned green, unsigned blue) {
    return static_cast<std::uint16_t>((blue << 10) | (green << 5) | red);
}

inline void CdCommand(Program& cpu, const std::array<std::uint16_t, 4>& words) {
    cpu.WaitBit(kHirq, 0x01);
    cpu.WriteWord(kHirq, 0xfffc); // acknowledge old completion and data-ready bits
    for (unsigned i = 0; i < words.size(); ++i) cpu.WriteWord(kCd + 0x18 + 4 * i, words[i]);
    cpu.WaitBit(kHirq, 0x01);
}

inline void TestDrive(Program& cpu) {
    cpu.WriteWord(kWork + kSaturnDiscProgress, 0x1001);
    const auto toc_wait = cpu.position;
    CdCommand(cpu, {0x0200, 0, 0, 0}); // Get table of contents
    cpu.ReadWord(kCd + 0x18);
    cpu.Load(2, 0x4000);
    cpu.Word(0x2028); // TST R2,R0, wait until a TOC response requests a transfer
    cpu.Target(cpu.Branch(0x8900), toc_wait);
    cpu.WaitBit(kHirq, 0x02);
    for (unsigned i = 0; i < 4; ++i) {
        cpu.ReadWord(kCdData);
        cpu.StoreWord(kWork + kSaturnToc + 2 * i);
    }
    CdCommand(cpu, {0x0600, 0, 0, 0}); // End the TOC transfer
    // A drive can acknowledge Get TOC while its initial cache still contains empty entries.
    cpu.ReadWord(kWork + kSaturnToc + 2);
    cpu.Load(2, kSaturnDataFad);
    cpu.Word(0x3020); // CMP/EQ R2,R0, check the first data track was found
    cpu.Target(cpu.Branch(0x8b00), toc_wait);
    cpu.WriteWord(kWork + kSaturnDiscProgress, 0x1002);

    // Turn on the SCSP mixer's level and its two ordinary CD audio inputs.
    cpu.WriteWord(0x05b00400, 0x000f);
    cpu.WriteWord(0x05b00216, 0x00e0);
    cpu.WriteWord(0x05b00236, 0x00e0);
    CdCommand(cpu, {0x1080, kSaturnAudioFad, 0x0080, kAudioSectors - 1}); // Play the authored audio track
    cpu.WriteWord(kWork + kSaturnDiscProgress, 0x1003);
}

inline void Write(const std::filesystem::path& path, std::span<const std::uint8_t> bytes) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream file(path, std::ios::binary);
    if (!file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size())))
        throw std::runtime_error("Could not write the Saturn diagnostic file");
}
} // namespace SaturnFixture

inline std::vector<std::uint8_t> DiagnosticSaturnBios() {
    using namespace SaturnFixture;
    std::vector<std::uint8_t> bios(0x80000);
    Program cpu{bios, {}};
    for (std::size_t reset : {0u, 8u}) {
        BigLong(bios, reset, static_cast<std::uint32_t>(cpu.position));
        BigLong(bios, reset + 4, 0x060ff000);
    }
    // Original in-emulator firmware starts here. The disc contains no executable code.
    cpu.WriteWord(kVdp2 + 0xac, 0x8000); // one back-screen colour per visible line
    cpu.WriteWord(kVdp2 + 0xae, 0x1000);
    constexpr auto top = kBackTable, bottom = kBackTable + 2 * kPanelLines;
    constexpr auto red = Color(29, 4, 6), green = Color(4, 31, 7);
    constexpr auto blue = Color(5, 7, 30), yellow = Color(31, 27, 4);
    cpu.FillBand(top, red);
    cpu.FillBand(bottom, blue);
    cpu.WriteWord(kVdp2, 0x8000); // 320 by 224, display on
    cpu.WriteWord(kWork + kSaturnMarker, 0x4e53);
    cpu.WriteWord(kWork + kSaturnMarker + 2, 0x5353);
    cpu.WriteWord(kWork + kSaturnState, 0);
    cpu.ReadByte(kBram);
    cpu.StoreWord(kWork + kSaturnSavedAtBoot);

    TestDrive(cpu);
    cpu.WriteByte(0x0010007d, 3); // enable two standard pads in SMPC direct mode
    cpu.WriteByte(0x00100079, 0x60);
    cpu.WriteByte(0x0010007b, 0x60);
    cpu.WriteByte(0x00100075, 0x40); // select the A-button group on each pad
    cpu.WriteByte(0x00100077, 0x40);
    const auto poll = cpu.position;
    cpu.WaitBit(kVdp2 + 4, 0x08, false);
    cpu.WaitBit(kVdp2 + 4, 0x08);
    const auto pad = [&](std::uint32_t port, std::size_t marker, std::uint32_t band,
                         std::uint16_t idle, std::uint16_t held, bool save) {
        cpu.ReadByte(port);
        cpu.Word(0xc904); // AND #4,R0, mask the active-low A button
        cpu.StoreWord(kWork + marker);
        cpu.Test(4);
        const auto pressed = cpu.Branch(0x8900);
        cpu.FillBand(band, idle);
        const auto next = cpu.Branch(0x8900); // FillBand leaves T set at the end of its loop
        cpu.Target(pressed, cpu.position);
        cpu.FillBand(band, held);
        if (save) cpu.WriteByte(kBram, kSaturnSaveValue);
        cpu.Target(next, cpu.position);
    };
    pad(0x00100075, kSaturnPad1, top, red, green, true);
    pad(0x00100077, kSaturnPad2, bottom, blue, yellow, false);
    cpu.Goto(poll);
    cpu.Finish();
    return bios;
}

inline std::filesystem::path WriteSaturnBios(const std::filesystem::path& directory) {
    const auto path = directory / "mpr-17933.bin";
    SaturnFixture::Write(path, DiagnosticSaturnBios());
    return path;
}

inline std::filesystem::path WriteSaturnDisc(const std::filesystem::path& directory) {
    using namespace SaturnFixture;
    std::vector<std::uint8_t> data((kSaturnAudioFad - kSaturnDataFad) * 2048);
    constexpr std::string_view product = "NS-TIDAL V1.000", title = "Nightshade Tidal Signal";
    std::copy(product.begin(), product.end(), data.begin() + 0x20);
    std::copy(title.begin(), title.end(), data.begin() + 0x60);
    Write(directory / "tidal-signal-data.bin", data);

    std::vector<std::uint8_t> audio(kAudioSectors * 2352);
    for (std::size_t frame = 0; frame < audio.size() / 4; ++frame) {
        const int phase = static_cast<int>(frame % 100);
        const int wave = ((phase < 50 ? phase : 100 - phase) - 25) * 240;
        const std::array stereo{wave, wave / 2};
        for (unsigned channel = 0; channel < stereo.size(); ++channel) {
            const auto sample = static_cast<std::uint16_t>(stereo[channel]);
            audio[frame * 4 + channel * 2] = static_cast<std::uint8_t>(sample);
            audio[frame * 4 + channel * 2 + 1] = static_cast<std::uint8_t>(sample >> 8);
        }
    }
    Write(directory / "tidal-signal-audio.bin", audio);
    const auto path = directory / "tidal-signal.cue";
    std::ofstream cue(path);
    cue << "FILE \"tidal-signal-data.bin\" BINARY\n  TRACK 01 MODE1/2048\n    INDEX 01 00:00:00\n"
           "FILE \"tidal-signal-audio.bin\" BINARY\n  TRACK 02 AUDIO\n    INDEX 01 00:00:00\n";
    if (!cue) throw std::runtime_error("Could not write the Saturn diagnostic cue sheet");
    return path;
}
} // namespace Nightshade::Retro::Test
