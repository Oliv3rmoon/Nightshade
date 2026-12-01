// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <algorithm>
#include <cassert>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <string_view>
#include <vector>

namespace Nightshade::Retro::Test {
inline constexpr std::size_t kPcePad = 4, kPceState = 5, kPceSavedAtBoot = 6, kPceDiscMarker = 8;
inline constexpr std::size_t kPceBankProbe = 7;
inline constexpr std::size_t kPceBattery = 0x20, kPceBatterySize = 0x800;
inline constexpr std::uint8_t PceSaveValue(bool optical) { return optical ? 0x43 : 0x48; }

namespace PceFixture {
struct Program {
    std::vector<std::uint8_t>& rom;
    std::size_t position = 0;
    void Emit(std::initializer_list<std::uint8_t> bytes) {
        position = std::copy(bytes.begin(), bytes.end(), rom.begin() + position) - rom.begin();
    }
    void WordInstruction(std::uint8_t opcode, std::uint16_t address) {
        Emit({opcode, static_cast<std::uint8_t>(address), static_cast<std::uint8_t>(address >> 8)});
    }
    void Read(std::uint16_t address) { WordInstruction(0xad, address); } // LDA absolute
    void Store(std::uint16_t address) { WordInstruction(0x8d, address); } // STA absolute
    void Literal(std::uint16_t address, std::uint8_t value) {
        Emit({0xa9, value});
        Store(address);
    }
    void Jump(std::size_t target) { WordInstruction(0x4c, 0xe000 + target); }
    std::size_t Branch(std::uint8_t opcode) {
        Emit({opcode, 0});
        return position - 1;
    }
    void BranchTo(std::size_t branch, std::size_t target) {
        const auto offset = static_cast<std::ptrdiff_t>(target) - static_cast<std::ptrdiff_t>(branch + 1);
        assert(offset >= -128 && offset <= 127);
        rom[branch] = static_cast<std::uint8_t>(offset);
    }
    void Vdc(std::uint8_t reg, std::uint16_t value) {
        Emit({0x03, reg, 0x13, static_cast<std::uint8_t>(value), 0x23, static_cast<std::uint8_t>(value >> 8)}); // ST0/ST1/ST2
    }
    void Color(std::uint8_t slot, std::uint16_t value) {
        Literal(0x0402, slot);
        Literal(0x0403, 0);
        Literal(0x0404, static_cast<std::uint8_t>(value));
        Literal(0x0405, static_cast<std::uint8_t>(value >> 8));
    }
    void TransferVideo(std::uint16_t address, std::uint16_t from, std::uint16_t count) {
        Vdc(0, address);
        Emit({0x03, 0x02}); // select VRAM write register
        WordInstruction(0xe3, from); // TIA source, then two I/O destinations $0002/$0003, then byte count
        Emit({0x02, 0x00, static_cast<std::uint8_t>(count), static_cast<std::uint8_t>(count >> 8)});
    }
};

inline void ReadDiagnosticSector(Program& code) {
    // Request LBA zero from the emulated CD drive with SCSI READ(6). Drain the
    // transaction and copy its first four bytes as the proof of disc access.
    constexpr std::uint16_t status = 0x1800, data = 0x1801, control = 0x1802;
    const auto ready = [&] {
        const auto wait = code.position;
        code.Read(status);
        code.Emit({0x29, 0x40});
        code.BranchTo(code.Branch(0xf0), wait);
    };
    const auto acknowledge = [&] {
        code.Literal(control, 0x80);
        code.Literal(control, 0x00);
    };
    const auto command = [&](std::initializer_list<std::uint8_t> bytes) {
        code.Literal(status, 0x00); // pulse selection on the SCSI bus
        for (const auto byte : bytes) {
            ready();
            code.Literal(data, byte);
            acknowledge();
        }
    };
    const auto restart = code.position;
    command({0x08, 0, 0, 0, 1, 0});
    code.Emit({0xa2, 0}); // LDX #0
    const auto read_next = code.position;
    ready();
    code.Read(status);
    code.Emit({0x29, 0x18, 0xc9, 0x08}); // data-in phase while I/O=1 and C/D=0
    const auto status_phase = code.Branch(0xd0);
    code.Emit({0xe0, 4}); // CPX #4
    const auto no_copy = code.Branch(0xb0);
    code.Read(data);
    code.WordInstruction(0x9d, 0x2000 + kPceDiscMarker); // STA marker,X
    code.Emit({0xe8}); // INX
    code.BranchTo(no_copy, code.position);
    acknowledge();
    code.Jump(read_next);
    code.BranchTo(status_phase, code.position);
    acknowledge(); // one status byte
    ready();
    acknowledge(); // one message byte, which releases the bus
    code.Emit({0xe0, 4});
    const auto read_ok = code.Branch(0xf0);
    code.Jump(restart); // retry if the target reported its initial disc change
    code.BranchTo(read_ok, code.position);

    // The PC Engine drive's start-position command plays audio from track 2.
    // The original CD fixture never enables PSG, so output proves CD-DA.
    code.Literal(0x180f, 0); // cancel the CD audio fader and set full volume
    command({0xd8, 1, 2, 0, 0, 0, 0, 0, 0, 0x80});
    ready();
    acknowledge();
    ready();
    acknowledge();
}

inline void Write(const std::filesystem::path& path, const std::vector<std::uint8_t>& bytes) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream file(path, std::ios::binary);
    file.write(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    assert(file.good());
}
} // namespace PceFixture

inline std::vector<std::uint8_t> DiagnosticPce(bool optical) {
    constexpr std::uint16_t ram = 0x2000, battery = 0x6000 + kPceBattery;
    constexpr std::size_t tiles = 0x0800, tilemap = 0x0900;
    std::vector<std::uint8_t> rom(optical ? 256 * 1024 : 8 * 1024, 0);
    PceFixture::Program code{rom};
    code.Emit({0x78, 0xd8, 0xd4, 0xa9, 0xff, 0x53, 0x01, 0xa9, 0xf8, 0x53, 0x02,
               0xa9, 0xf7, 0x53, 0x08, 0xa2, 0xff, 0x9a}); // SEI CLD CSH; map I/O, work RAM, BRAM; TXS
    if (optical) {
        PceFixture::ReadDiagnosticSector(code);
        code.Literal(0x1807, 0x80); // enable optical hardware's backup memory gate
    }
    code.Read(battery);
    code.Store(ram + kPceSavedAtBoot);
    code.Literal(ram, 'N');
    code.Literal(ram + 1, 'P');
    code.Literal(ram + 2, optical ? 'D' : 'H');
    code.Literal(ram + 3, '1');
    code.Literal(ram + kPceState, 0);
    code.Literal(0x2010, 0x33);
    code.Emit({0xa9, 0xf9, 0x53, 0x04}); // map the next physical RAM bank at $4000
    code.Literal(0x4010, 0x71);
    code.Read(0x2010); // normal PC Engine mirrors the write, SuperGrafx has a separate bank
    code.Store(ram + kPceBankProbe);

    code.Literal(0x0400, 0); // 256-pixel dot clock, color output
    code.Vdc(5, 0); // blank the display during setup
    code.Vdc(7, 0); // horizontal scroll
    code.Vdc(8, 0); // vertical scroll
    code.Vdc(9, 0); // 32 x 32 background tiles
    code.Vdc(10, 0x0202);
    code.Vdc(11, 0x041f); // 32 eight-pixel columns
    code.Vdc(12, 0x0f02);
    code.Vdc(13, 0x00ef); // 240 scan lines
    code.Vdc(14, 0x0004);
    code.Color(0, 0);
    code.Color(1, 0x007); // blue field
    code.Color(2, 0x038); // red panel
    code.Color(3, 0x1f8); // yellow trim
    code.TransferVideo(0x0800, 0xe000 + tiles, 96);
    code.TransferVideo(0x0000, 0xe000 + tilemap, 2048);
    code.Vdc(5, 0x0088); // enable the background and VBlank status; CPU IRQs remain masked

    if (!optical) {
        code.Literal(0x0800, 0); // PSG channel 0
        code.Literal(0x0801, 0xff);
        code.Literal(0x0802, 0xfd);
        code.Literal(0x0803, 0x00);
        code.Literal(0x0804, 0x1f);
        code.Literal(0x0805, 0xff);
        for (unsigned i = 0; i < 32; ++i)
            code.Literal(0x0806, static_cast<std::uint8_t>(i));
        code.Literal(0x0804, 0x9f); // enable wavetable output
    }

    const auto poll = code.position;
    code.Read(0x0000);
    code.Emit({0x29, 0x20}); // VDC vertical blank
    code.BranchTo(code.Branch(0xf0), poll);
    code.Literal(0x1000, 0x03); // reset the multitap counter
    code.Literal(0x1000, 0x01);
    code.Literal(0x1000, 0x00); // first gamepad's action nibble
    code.Read(0x1000);
    code.Emit({0x29, 0x0f});
    code.Store(ram + kPcePad);
    code.Emit({0x29, 0x02}); // active-low II
    const auto on_press = code.Branch(0xf0);
    code.Color(2, 0x038);
    code.Jump(poll);
    code.BranchTo(on_press, code.position);
    code.Color(2, 0x1c0);
    code.Literal(battery, PceSaveValue(optical));
    code.Jump(poll);
    assert(code.position < tiles);

    for (unsigned y = 0; y < 8; ++y) {
        rom[tiles + y * 2] = 0xff;
        rom[tiles + 32 + y * 2 + 1] = 0xff;
        rom[tiles + 64 + y * 2] = rom[tiles + 64 + y * 2 + 1] = 0xff;
    }
    for (unsigned y = 0; y < 32; ++y) {
        for (unsigned x = 0; x < 32; ++x) {
            auto& tile = rom[tilemap + (y * 32 + x) * 2];
            tile = 0x80;
            if (y >= 7 && y <= 22 && x >= 8 && x <= 23)
                tile = (y == 7 || y == 22) ? 0x82 : 0x81;
        }
    }
    for (std::size_t vector = 0x1ff6; vector < 0x2000; vector += 2)
        rom[vector + 1] = 0xe0; // all vectors point into the original code's first ROM bank
    return rom;
}

inline std::filesystem::path WritePceDiagnosticDisc(const std::filesystem::path& directory) {
    std::vector<std::uint8_t> track(32 * 2048, 0);
    constexpr std::string_view identity = "CD01 NIGHTSHADE PC ENGINE DIAGNOSTIC";
    std::copy(identity.begin(), identity.end(), track.begin());
    PceFixture::Write(directory / "diagnostic.bin", track);
    std::vector<std::uint8_t> audio(300 * 2352); // 4 seconds of original stereo PCM at 44.1 kHz
    const auto tone = [](unsigned phase) { return static_cast<std::uint16_t>(160 * (phase < 50 ? int(phase) : 100 - int(phase)) - 4000); };
    for (std::size_t i = 0; i < audio.size() / 4; ++i) {
        const auto left = tone(i % 100), right = tone((2 * i) % 100);
        audio[4 * i] = left & 0xff;
        audio[4 * i + 1] = left >> 8;
        audio[4 * i + 2] = right & 0xff;
        audio[4 * i + 3] = right >> 8;
    }
    PceFixture::Write(directory / "audio.bin", audio);
    const auto path = directory / "diagnostic.cue";
    std::ofstream cue(path, std::ios::binary);
    cue << "FILE \"diagnostic.bin\" BINARY\n  TRACK 01 MODE1/2048\n    INDEX 01 00:00:00\n"
           "FILE \"audio.bin\" BINARY\n  TRACK 02 AUDIO\n    INDEX 01 00:00:00\n";
    assert(cue.good());
    return path;
}
} // namespace Nightshade::Retro::Test
