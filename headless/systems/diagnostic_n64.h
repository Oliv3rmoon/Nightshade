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
// Original MIPS cartridge and original tiny loader. No Nintendo IPL, firmware,
// SDK objects or commercial game data. Exercises CPU, VI framebuffer, AI audio
// and a PIF controller packet. This is a host diagnostic, not a retail cartridge.
inline std::vector<std::uint8_t> DiagnosticN64() {
    std::vector<std::uint32_t> code;
    std::map<std::string, std::size_t> labels;
    std::vector<std::pair<std::size_t, std::string>> branches;
    const auto emit = [&](std::uint32_t word) { code.push_back(word); };
    const auto imm = [&](unsigned op, unsigned rt, unsigned rs, unsigned value) {
        emit((op << 26) | (rs << 21) | (rt << 16) | (value & 65535));
    };
    const auto li = [&](unsigned rt, std::uint32_t value) {
        imm(15,rt,0,value >> 16); imm(13,rt,rt,value);
    };
    const auto label = [&](const char* name) { labels[name] = code.size(); };
    const auto branch = [&](unsigned op, unsigned rs, unsigned rt, const char* name) {
        imm(op,rt,rs,0); branches.emplace_back(code.size()-1,name); emit(0);
    };
    // Mark CPU execution in uncached RDRAM.
    li(16,0xa0000100); li(8,0x4e363454); imm(43,8,16,0);
    li(9,0xa0100000);
    for (unsigned stripe = 0; stripe < 3; ++stripe) {
        const std::uint32_t color[] = {0xf801f801,0x07c107c1,0x003f003f};
        li(8,color[stripe]); li(10,320*80/2);
        const auto name = "stripe" + std::to_string(stripe); label(name.c_str());
        imm(43,8,9,0); imm(9,9,9,4); imm(9,10,10,-1); branch(5,10,0,name.c_str());
    }
    li(17,0xa4400000); // VI: NTSC, progressive, RGBA5551, resample only
    for (const auto& [offset,value] : std::map<unsigned,std::uint32_t>{
        {0,0x3202},{4,0x100000},{8,320},{12,2},{20,0x03e52239},{24,525},
        {28,3093},{32,0x0c150c15},{36,0x006c02ec},{40,0x002501ff},
        {44,0x000e0204},{48,0x200},{52,0x400}}) {
        li(8,value); imm(43,8,17,offset);
    }
    // Original stereo square wave, 32 samples per period, 1024 stereo frames.
    li(9,0xa0180000); li(10,1024); label("audio-fill");
    imm(12,11,10,16); branch(4,11,0,"negative"); li(8,0x20002000); branch(4,0,0,"audio-store");
    label("negative"); li(8,0xe000e000); label("audio-store");
    imm(43,8,9,0); imm(9,9,9,4); imm(9,10,10,-1); branch(5,10,0,"audio-fill");
    li(18,0xa4500000); li(8,1); imm(43,8,18,8); li(8,1103); imm(43,8,18,16); li(8,15); imm(43,8,18,20);
    li(19,0xa4800000); li(20,0xa0190000);
    label("frame");
    imm(35,8,16,4); imm(9,8,8,1); imm(43,8,16,4); // heartbeat
    imm(35,8,18,12); li(9,0x80000000); emit((8<<21)|(9<<16)|(8<<11)|0x24); // AND
    branch(5,8,0,"input");
    li(8,0x180000); imm(43,8,18,0); li(8,4096); imm(43,8,18,4);
    label("input");
    for (unsigned i=0;i<64;i+=4) imm(43,0,20,i);
    li(8,0x010401ff); imm(43,8,20,0); li(8,0xfffffffe); imm(43,8,20,4); li(8,1); imm(43,8,20,60);
    li(8,0x190000); imm(43,8,19,0); li(8,0x1fc007c0); imm(43,8,19,16);
    label("pif-write"); imm(35,8,19,24); imm(12,8,8,3); branch(5,8,0,"pif-write");
    li(8,0x190000); imm(43,8,19,0); li(8,0x1fc007c0); imm(43,8,19,4);
    label("pif-read"); imm(35,8,19,24); imm(12,8,8,3); branch(5,8,0,"pif-read");
    imm(35,8,20,0); imm(43,8,16,8); imm(35,8,20,4); imm(43,8,16,12);
    // Wait for a new scanline before polling again. CPU interrupts stay masked.
    imm(35,9,17,16); label("scanline"); imm(35,8,17,16); branch(4,8,9,"scanline");
    branch(4,0,0,"frame");
    for (const auto& [at,name] : branches) {
        const auto delta = std::int64_t(labels.at(name))-std::int64_t(at+1);
        assert(delta >= -32768 && delta <= 32767); code[at] |= std::uint16_t(delta);
    }
    assert(code.size()*4 < 4096);
    std::vector<std::uint8_t> rom(16384,0);
    const auto word = [&](unsigned at,std::uint32_t value) {
        for (unsigned i=0;i<4;++i) rom[at+i]=std::uint8_t(value >> (24-8*i));
    };
    word(0,0x80371240); word(8,0x80000400);
    const std::string title="NIGHTSHADE N64 TEST  "; std::copy(title.begin(),title.end(),rom.begin()+32);
    rom[0x3e]='E';
    // IPL3 replacement: copy our program from cartridge to RDRAM, then jump.
    const std::uint32_t loader[]{0x3c08b000,0x35081000,0x3c09a000,0x35290400,0x240a1000,
        0x8d0b0000,0xad2b0000,0x25080004,0x25290004,0x254afffc,0x1540fffa,0,
        0x3c088000,0x35080400,0x01000008,0};
    unsigned at=0x40; for (auto value:loader) { word(at,value); at+=4; }
    at=0x1000; for (auto value:code) { word(at,value); at+=4; }
    return rom;
}
} // namespace Nightshade::Retro::Test
