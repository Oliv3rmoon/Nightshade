// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <span>
#include <string_view>
#include <vector>

namespace Nightshade::Retro::Test {
inline constexpr std::size_t kPs1BootMarker = 0x12000;
inline constexpr std::size_t kPs1PadMarker = 0x12004;
inline constexpr std::size_t kPs1StateMarker = 0x12008;
inline constexpr std::uint32_t kPs1DiscBoot = 0x3144534e;
inline constexpr std::uint32_t kPs1BiosBoot = 0x3142534e;

namespace Ps1Fixture {
// The diagnostic uses just the R3000A instructions needed to exercise the GPU,
// SPU and first controller. Branch and load delays are kept explicit.
enum Register : unsigned { zero = 0, t0 = 8, t1, t2, t3, s0 = 16, s1, s2, s3, s4 };

struct Program {
    std::vector<std::uint32_t> words;
    std::size_t Here() const { return words.size(); }
    void Nop() { words.push_back(0); }
    void Immediate(unsigned op, Register reg, Register base, std::uint16_t value) {
        words.push_back((op << 26) | (base << 21) | (reg << 16) | value);
    }
    void Constant(Register reg, std::uint32_t value) {
        if (value > 0xffff) Immediate(15, reg, zero, value >> 16); // LUI
        Immediate(13, reg, value > 0xffff ? reg : zero, value & 0xffff); // ORI
    }
    void Mask(Register reg, Register source, std::uint16_t bits) { Immediate(12, reg, source, bits); }
    void Store(Register reg, Register base, unsigned offset = 0) { Immediate(43, reg, base, offset); }
    void StoreByte(Register reg, Register base, unsigned offset = 0) { Immediate(40, reg, base, offset); }
    void Half(Register base, unsigned offset, std::uint16_t value) {
        Constant(t0, value);
        Immediate(41, t0, base, offset); // SH
    }
    void Word(Register base, unsigned offset, std::uint32_t value) {
        Constant(t0, value);
        Store(t0, base, offset);
    }
    void Byte(Register base, unsigned offset, std::uint8_t value) {
        Constant(t0, value);
        StoreByte(t0, base, offset);
    }
    void ReadByte(Register reg, Register base, unsigned offset = 0) {
        Immediate(36, reg, base, offset); // LBU
        Nop();
    }
    std::size_t Equal(Register lhs, Register rhs) {
        const auto branch = Here();
        Immediate(4, rhs, lhs, 0); // BEQ
        Nop();
        return branch;
    }
    void BranchTo(std::size_t branch, std::size_t target) {
        const auto distance = static_cast<std::ptrdiff_t>(target) - static_cast<std::ptrdiff_t>(branch + 1);
        assert(distance >= -32768 && distance <= 32767);
        words[branch] = (words[branch] & 0xffff0000) | static_cast<std::uint16_t>(distance);
    }
    void Goto(std::size_t target) { BranchTo(Equal(zero, zero), target); }
    void Add(Register reg, Register base, std::int16_t amount) { Immediate(9, reg, base, amount); }
    void Jump(Register dest) { words.push_back(dest << 21 | 8); Nop(); } // JR
    void Fill(std::uint32_t bgr, unsigned x, unsigned y, unsigned width, unsigned height) {
        Word(s0, 0, 0x02000000 | bgr);
        Word(s0, 0, (y << 16) | x);
        Word(s0, 0, (height << 16) | width);
    }
    void Transfer(std::uint8_t tx, Register rx) {
        Byte(s1, 0, tx);
        const auto wait = Here();
        ReadByte(t1, s1, 4); // JOY_STAT
        Mask(t1, t1, 2); // receive byte available
        BranchTo(Equal(t1, zero), wait);
        ReadByte(rx, s1);
    }
};

inline Program BuildProgram(std::uint32_t boot_marker) {
    Program code;
    code.Constant(s0, 0xbf801810); // GPU GP0 / GP1
    code.Constant(s1, 0xbf801040); // SIO0 controller
    code.Constant(s2, 0x80012000); // diagnostic work RAM
    code.Constant(s3, 0xbf801c00); // SPU
    code.Word(s2, 0, boot_marker);
    code.Store(zero, s2, 4);
    code.Store(zero, s2, 8);

    code.Word(s0, 4, 0x00000000); // reset GPU
    code.Word(s0, 4, 0x05000000); // display origin
    code.Word(s0, 4, 0x06c60260); // horizontal range
    code.Word(s0, 4, 0x07042018); // vertical range
    code.Word(s0, 4, 0x08000001); // 320 by 240, NTSC, 15-bit color
    code.Word(s0, 4, 0x03000000); // enable display
    code.Fill(0x582d12, 0, 0, 320, 240);
    code.Fill(0x30c0d8, 96, 48, 128, 40);

    code.Half(s3, 0x1aa, 0xfc00); // enable and unmute SPU, set active noise clock
    code.Half(s3, 0x180, 0x3fff); // main output, left
    code.Half(s3, 0x182, 0x3fff); // main output, right
    code.Half(s3, 0x000, 0x1000); // voice zero, left
    code.Half(s3, 0x002, 0x1000); // voice zero, right
    code.Half(s3, 0x004, 0x1000); // pitch
    code.Half(s3, 0x008, 0x000f); // quick attack, high sustain level
    code.Half(s3, 0x00a, 0x0000); // increase sustain
    code.Half(s3, 0x194, 0x0001); // internal noise source, no embedded samples
    code.Half(s3, 0x188, 0x0001); // key on voice zero

    code.Half(s1, 0x0a, 0x0040); // reset SIO0
    code.Half(s1, 0x08, 0x000d); // one stop bit, eight data bits
    code.Half(s1, 0x0e, 0x0088); // controller baud
    code.Constant(s4, 2); // force initial paint
    const auto poll = code.Here();
    code.Half(s1, 0x0a, 0x0003); // select controller port one and enable transmit
    code.Transfer(0x01, t2); // controller address
    code.Transfer(0x42, t2); // read controller state
    code.Transfer(0x00, t2); // signature
    code.Transfer(0x00, t2); // low buttons
    code.Transfer(0x00, t3); // high buttons
    code.Half(s1, 0x0a, 0x0000); // end poll
    code.Mask(t3, t3, 0x40); // active-low Cross button
    code.Store(t3, s2, 4);
    code.BranchTo(code.Equal(t3, s4), poll);
    code.Immediate(13, s4, t3, 0); // retain last state
    const auto on_press = code.Equal(t3, zero);
    code.Fill(0x3830d0, 96, 120, 128, 72);
    code.Goto(poll);
    code.BranchTo(on_press, code.Here());
    code.Fill(0x30d848, 96, 120, 128, 72);
    code.Goto(poll);
    return code;
}

inline Program BuildDiagnosticFirmware() {
    Program code;
    code.Constant(s2, 0x80012000);
    code.Word(s2, 0, kPs1BiosBoot);
    code.Constant(s0, 0xbf801800); // CD-ROM registers
    code.Byte(s0, 0, 1);
    code.Byte(s0, 3, 0x5f); // clear pending interrupt and parameters
    const auto acknowledge = [&] {
        code.Byte(s0, 0, 1);
        const auto wait = code.Here();
        code.ReadByte(t1, s0, 3);
        code.Mask(t1, t1, 7);
        code.BranchTo(code.Equal(t1, zero), wait);
        code.ReadByte(t2, s0, 1);
        code.Byte(s0, 3, 0x1f);
        code.Byte(s0, 0, 0);
    };
    // Read the one sector containing the matching diagnostic program. The
    // track is generated below with a fixed layout and a fixed destination.
    code.Byte(s0, 0, 0);
    code.Byte(s0, 2, 0x00); // two-second lead-in plus LBA 23
    code.Byte(s0, 2, 0x02);
    code.Byte(s0, 2, 0x23);
    code.Byte(s0, 1, 0x02); // Setloc
    acknowledge();
    code.Byte(s0, 1, 0x06); // ReadN command acknowledgement, then data ready
    acknowledge();
    acknowledge();
    code.Byte(s0, 3, 0x80); // request the 2048-byte data payload
    code.Constant(s1, 0xa0010000);
    code.Constant(s3, 0xa0010800);
    const auto copy = code.Here();
    code.ReadByte(t2, s0, 2);
    code.StoreByte(t2, s1);
    code.Add(s1, s1, 1);
    const auto copied = code.Equal(s1, s3);
    code.Goto(copy);
    code.BranchTo(copied, code.Here());
    code.Byte(s0, 3, 0);
    code.Byte(s0, 1, 0x09); // pause sector streaming
    code.Constant(s1, 0xa0010000);
    code.Jump(s1);
    return code;
}

inline void Little(std::span<std::uint8_t> bytes, std::size_t at, std::uint32_t value, unsigned size) {
    for (unsigned i = 0; i < size; ++i) bytes[at + i] = static_cast<std::uint8_t>(value >> (8 * i));
}
inline void Big(std::span<std::uint8_t> bytes, std::size_t at, std::uint32_t value, unsigned size) {
    for (unsigned i = 0; i < size; ++i) bytes[at + size - 1 - i] = static_cast<std::uint8_t>(value >> (8 * i));
}
inline void Both(std::span<std::uint8_t> bytes, std::size_t at, std::uint32_t value, unsigned size) {
    Little(bytes, at, value, size);
    Big(bytes, at + size, value, size);
}
inline void Text(std::span<std::uint8_t> bytes, std::size_t at, std::string_view text) {
    std::copy(text.begin(), text.end(), bytes.begin() + at);
}
inline void CopyProgram(std::span<std::uint8_t> bytes, std::size_t at, const Program& code) {
    for (const auto word : code.words) {
        Little(bytes, at, word, 4);
        at += 4;
    }
}

inline std::size_t DirectoryRecord(std::span<std::uint8_t> bytes, std::uint32_t sector, std::uint32_t size,
                                   bool directory, std::string_view name) {
    const auto length = 33 + name.size() + (name.size() % 2 == 0);
    bytes[0] = static_cast<std::uint8_t>(length);
    Both(bytes, 2, sector, 4);
    Both(bytes, 10, size, 4);
    bytes[18] = 126; // years since 1900
    bytes[19] = bytes[20] = 1;
    bytes[25] = directory ? 2 : 0;
    Both(bytes, 28, 1, 2);
    bytes[32] = static_cast<std::uint8_t>(name.size());
    Text(bytes, 33, name);
    return length;
}

inline std::vector<std::uint8_t> Disc() {
    constexpr std::size_t sector_size = 2048;
    constexpr std::size_t sector_count = 32;
    constexpr unsigned root_sector = 20, config_sector = 21, program_sector = 22;
    constexpr std::string_view config = "BOOT = cdrom:\\NIGHTSHD.EXE;1\r\nTCB = 4\r\nEVENT = 16\r\nSTACK = 801FFF00\r\n";
    constexpr std::string_view null_name("\x00", 1), parent_name("\x01", 1);
    std::vector<std::uint8_t> disc(sector_count * sector_size);
    const auto sector = [&](unsigned lba) { return std::span(disc).subspan(lba * sector_size, sector_size); };
    auto primary = sector(16);
    primary[0] = 1;
    Text(primary, 1, "CD001");
    primary[6] = 1;
    std::fill(primary.begin() + 8, primary.begin() + 72, ' ');
    Text(primary, 8, "PLAYSTATION");
    Text(primary, 40, "NIGHTSHADE_DIAGNOSTIC");
    Both(primary, 80, sector_count, 4);
    Both(primary, 120, 1, 2);
    Both(primary, 124, 1, 2);
    Both(primary, 128, sector_size, 2);
    Both(primary, 132, 10, 4);
    Little(primary, 140, 18, 4);
    Big(primary, 148, 19, 4);
    DirectoryRecord(primary.subspan(156), root_sector, sector_size, true, null_name);
    primary[881] = 1;
    auto end = sector(17);
    end[0] = 255;
    Text(end, 1, "CD001");
    end[6] = 1;
    sector(18)[0] = sector(19)[0] = 1;
    Little(sector(18), 2, root_sector, 4);
    Big(sector(19), 2, root_sector, 4);
    Little(sector(18), 6, 1, 2);
    Big(sector(19), 6, 1, 2);
    auto root = sector(root_sector);
    root = root.subspan(DirectoryRecord(root, root_sector, sector_size, true, null_name));
    root = root.subspan(DirectoryRecord(root, root_sector, sector_size, true, parent_name));
    root = root.subspan(DirectoryRecord(root, config_sector, config.size(), false, "SYSTEM.CNF;1"));
    DirectoryRecord(root, program_sector, 2 * sector_size, false, "NIGHTSHD.EXE;1");
    Text(sector(config_sector), 0, config);
    auto executable = sector(program_sector);
    Text(executable, 0, "PS-X EXE");
    Little(executable, 0x10, 0x80010000, 4); // entry point
    Little(executable, 0x18, 0x80010000, 4); // load address
    Little(executable, 0x1c, sector_size, 4); // one padded sector of code
    Little(executable, 0x30, 0x801fff00, 4); // stack pointer
    CopyProgram(sector(program_sector + 1), 0, BuildProgram(kPs1DiscBoot));
    return disc;
}

inline std::vector<std::uint8_t> RawTrack() {
    constexpr std::size_t payload_size = 2048, raw_size = 2352;
    const auto disc = Disc();
    std::vector<std::uint8_t> raw(disc.size() / payload_size * raw_size);
    const auto bcd = [](unsigned value) { return (value / 10 << 4) | (value % 10); };
    for (unsigned lba = 0; lba < disc.size() / payload_size; ++lba) {
        auto sector = std::span(raw).subspan(lba * raw_size, raw_size);
        std::fill(sector.begin() + 1, sector.begin() + 11, 0xff);
        const auto frame = lba + 150;
        sector[12] = bcd(frame / 4500);
        sector[13] = bcd((frame / 75) % 60);
        sector[14] = bcd(frame % 75);
        sector[15] = 2; // Mode 2 Form 1, data submode bits in the repeated XA subheader
        sector[18] = sector[22] = 8;
        std::copy_n(disc.begin() + lba * payload_size, payload_size, sector.begin() + 24);
    }
    return raw;
}

inline void Write(const std::filesystem::path& path, std::span<const std::uint8_t> bytes) {
    std::ofstream file(path, std::ios::binary);
    file.write(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    assert(file.good());
}
} // namespace Ps1Fixture

inline std::filesystem::path WritePs1DiagnosticDisc(const std::filesystem::path& directory) {
    std::filesystem::create_directories(directory);
    Ps1Fixture::Write(directory / "diagnostic.bin", Ps1Fixture::RawTrack());
    const auto path = directory / "diagnostic.cue";
    std::ofstream cue(path, std::ios::binary);
    cue << "FILE \"diagnostic.bin\" BINARY\n  TRACK 01 MODE2/2352\n    INDEX 01 00:00:00\n";
    assert(cue.good());
    return path;
}

// Test firmware reads the generated diagnostic's fixed payload sector through
// the emulated CD controller. Its only intended media is the disc above.
inline void WritePs1DiagnosticBios(const std::filesystem::path& path) {
    std::filesystem::create_directories(path.parent_path());
    std::vector<std::uint8_t> image(512 * 1024);
    Ps1Fixture::CopyProgram(image, 0, Ps1Fixture::BuildDiagnosticFirmware());
    Ps1Fixture::Write(path, image);
}
} // namespace Nightshade::Retro::Test
