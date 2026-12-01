// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <algorithm>
#include <cassert>
#include <cstdint>
#include <map>
#include <string>
#include <vector>
namespace Nightshade::Retro::Test {
// Original LoROM cartridge: 65816 code polls the A button, changes the backdrop,
// and records it alongside a boot counter in battery RAM. An original SPC700
// program produces DSP noise, testing both CPU execution and the audio path.
inline std::vector<std::uint8_t> DiagnosticSNES(unsigned battery_base = 0x700000, unsigned frame_hook = 0) {
    std::vector<std::uint8_t> spc;
    const auto dsp = [&](std::uint8_t reg, std::uint8_t value) {
        spc.insert(spc.end(), {0x8f,reg,0xf2,0x8f,value,0xf3}); // MOV dp,#imm
    };
    spc.push_back(0x20); // CLRP
    // Sample directory at $0300, silent looping BRR block at $0400.
    for (const auto& [address, value] : std::map<unsigned, unsigned>{{0x300,0},{0x301,4},{0x302,0},{0x303,4},
            {0x400,3},{0x401,0},{0x402,0},{0x403,0},{0x404,0},{0x405,0},{0x406,0},{0x407,0},{0x408,0}})
        spc.insert(spc.end(), {0xe8, std::uint8_t(value), 0xc5, std::uint8_t(address), std::uint8_t(address >> 8)});
    dsp(0x6c,0x3f); // FLG: disable echo, fastest noise clock, release reset/mute
    dsp(0x0c,0x40); dsp(0x1c,0x40); // master left/right
    dsp(0x00,0x40); dsp(0x01,0x40); // voice left/right
    dsp(0x02,0); dsp(0x03,0x10); dsp(0x04,0); // pitch, source number
    dsp(0x05,0); dsp(0x07,0x7f); // direct gain
    dsp(0x5d,3); dsp(0x3d,1); dsp(0x5c,0); dsp(0x4c,1); // DIR, NON, KOFF, KON
    spc.insert(spc.end(), {0x2f,0xfe}); // BRA self
    assert(spc.size() < 256);
    std::vector<std::uint8_t> code;
    std::map<std::string,std::size_t> labels;
    std::vector<std::pair<std::size_t,std::string>> branches;
    auto emit = [&](std::initializer_list<std::uint8_t> bytes) { code.insert(code.end(), bytes); };
    auto label = [&](const char* name) { labels[name] = code.size(); };
    auto branch = [&](std::uint8_t opcode, const char* name) { emit({opcode,0}); branches.emplace_back(code.size()-1,name); };
    auto store = [&](unsigned address, unsigned value) { emit({0xa9,std::uint8_t(value),0x8d,std::uint8_t(address),std::uint8_t(address>>8)}); };
    auto long_address = [&](std::uint8_t opcode, unsigned address) {
        emit({opcode, std::uint8_t(address), std::uint8_t(address >> 8), std::uint8_t(address >> 16)});
    };
    emit({0x78,0xd8,0xa2,0xff,0x9a}); // SEI; CLD; LDX #$ff; TXS (emulation mode)
    store(0x4200,0); store(0x2100,0x80); store(0x212c,0); store(0x212d,0);
    long_address(0xaf, battery_base); emit({0x1a}); long_address(0x8f, battery_base); // boot counter
    emit({0xa9,0x6e}); long_address(0x8f, battery_base+4); // CPU execution marker
    label("apu-ready"); emit({0xad,0x40,0x21,0xc9,0xaa}); branch(0xd0,"apu-ready");
    store(0x2142,0); store(0x2143,2); store(0x2141,1); store(0x2140,0xcc);
    label("apu-ack"); emit({0xad,0x40,0x21,0xc9,0xcc}); branch(0xd0,"apu-ack");
    emit({0xa2,0}); label("upload");
    emit({0xbd,0,0}); const auto spc_address = code.size()-2; // LDA absolute,X
    emit({0x8d,0x41,0x21,0x8a,0x8d,0x40,0x21}); // byte then counter
    label("upload-ack"); emit({0xcd,0x40,0x21}); branch(0xd0,"upload-ack");
    emit({0xe8,0xe0,std::uint8_t(spc.size())}); branch(0xd0,"upload");
    store(0x2141,0); store(0x2142,0); store(0x2143,2);
    emit({0x8a,0x1a,0x1a,0x8d,0x40,0x21}); // execute uploaded program
    store(0x2100,0x0f); // display on
    label("frame"); emit({0xad,0x12,0x42}); branch(0x30,"frame"); // leave vblank
    label("vblank"); emit({0xad,0x12,0x42}); branch(0x10,"vblank");
    store(0x4016,1); store(0x4016,0); emit({0xa2,8});
    label("joy"); emit({0xad,0x16,0x40,0xca}); branch(0xd0,"joy");
    emit({0xad,0x16,0x40,0x29,1,0x85,2}); long_address(0x8f, battery_base+1); // A -> RAM and battery
    if (frame_hook) long_address(0x22, frame_hook); // optional JSL to another test routine
    store(0x2121,0); emit({0xa5,2}); branch(0xf0,"blue");
    store(0x2122,0x1f); store(0x2122,0); branch(0x80,"frame");
    label("blue"); store(0x2122,0); store(0x2122,0x7c); branch(0x80,"frame");
    const auto address = 0x8000 + code.size();
    code[spc_address] = address & 255; code[spc_address+1] = address >> 8;
    for (const auto& [at, name] : branches) {
        const auto delta = std::int64_t(labels.at(name))-std::int64_t(at+1);
        assert(delta >= -128 && delta <= 127); code[at] = std::uint8_t(delta);
    }
    code.insert(code.end(),spc.begin(),spc.end());
    std::vector<std::uint8_t> rom(32768,0);
    std::copy(code.begin(),code.end(),rom.begin());
    const std::string title = "NIGHTSHADE SNES TEST  ";
    std::copy(title.begin(),title.end(),rom.begin()+0x7fc0);
    rom[0x7fd5]=0x20; rom[0x7fd6]=2; rom[0x7fd7]=5; rom[0x7fd8]=3; rom[0x7fd9]=1;
    for (unsigned vector : {0x7fea,0x7fee,0x7ffa,0x7ffc,0x7ffe}) { rom[vector]=0; rom[vector+1]=0x80; }
    // Checksum and complement contribute a fixed 510 to their own sum.
    unsigned checksum = 510; for (auto byte : rom) checksum += byte;
    checksum &= 65535; const unsigned complement = checksum ^ 65535;
    rom[0x7fdc]=complement & 255; rom[0x7fdd]=complement >> 8;
    rom[0x7fde]=checksum & 255; rom[0x7fdf]=checksum >> 8;
    return rom;
}
} // namespace Nightshade::Retro::Test
