// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <algorithm>
#include <array>
#include <cassert>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <span>
#include <string_view>
#include <vector>

namespace Nightshade::Retro::Test {
inline constexpr unsigned kGwWidth = 480, kGwHeight = 272;
inline constexpr unsigned kGwLockY = 131, kGwCenterX = 240, kGwLeftX = 128, kGwRightX = 352;
inline constexpr std::string_view kGwFixtureName = "orbital-survey.mgw";
inline constexpr std::string_view kGwSaveKey = "survey-lock";

namespace GwFixture {
inline constexpr std::uint16_t Rgb565(unsigned r, unsigned g, unsigned b) {
    return static_cast<std::uint16_t>((r >> 3) << 11 | (g >> 2) << 5 | (b >> 3));
}
inline constexpr std::uint16_t kWarm = Rgb565(244, 100, 46), kLocked = Rgb565(44, 220, 162);

inline void Big(std::vector<std::uint8_t>& bytes, std::uint32_t value, unsigned size) {
    while (size > 0) bytes.push_back(static_cast<std::uint8_t>(value >> (8 * --size)));
}

template<class Paint>
std::vector<std::uint8_t> Image(unsigned width, unsigned height, Paint paint) {
    // RetroLuxury stores one row offset and one chunk per row. Zero represents
    // transparency here. The opaque runs carry individual RGB565 pixels.
    std::vector<std::uint8_t> rows, runs;
    std::uint32_t opaque_pixels = 0;
    std::vector<std::uint16_t> pixels(width);
    for (unsigned y = 0; y < height; ++y) {
        Big(rows, static_cast<std::uint32_t>(runs.size()), 4);
        for (unsigned x = 0; x < width; ++x) pixels[x] = paint(x, y);
        unsigned count = 1;
        for (unsigned x = 1; x < width; ++x) count += (pixels[x] == 0) != (pixels[x - 1] == 0);
        Big(runs, 1, 2); // first (and only) chunk starts one word into the row
        Big(runs, count, 2);
        for (unsigned x = 0; x < width;) {
            const bool opaque = pixels[x] != 0;
            unsigned end = x + 1;
            while (end < width && (pixels[end] != 0) == opaque) ++end;
            Big(runs, (opaque ? 0x8000u : 0u) | (end - x), 2);
            if (opaque) {
                opaque_pixels += end - x;
                for (unsigned cell = x; cell < end; ++cell) Big(runs, pixels[cell], 2);
            }
            x = end;
        }
    }
    std::vector<std::uint8_t> image;
    Big(image, width, 2);
    Big(image, height, 2);
    Big(image, opaque_pixels, 4);
    image.insert(image.end(), rows.begin(), rows.end());
    image.insert(image.end(), runs.begin(), runs.end());
    return image;
}

inline std::uint16_t Scope(unsigned x, unsigned y) {
    const int dx = static_cast<int>(x) - 240, dy = static_cast<int>(y) - 136;
    const int orbit = dx * dx + 3 * dy * dy;
    if (x == 32 || x == 447 || y == 24 || y == 245) return Rgb565(44, 92, 107);
    if (std::abs(dy) < 8 && (std::abs(dx - 112) == 29 || std::abs(dx + 112) == 29 || std::abs(dx) == 29))
        return Rgb565(56, 115, 124);
    if (std::abs(orbit - 112 * 112) < 220 || std::abs(orbit - 171 * 171) < 290)
        return Rgb565(38, 81, 103);
    if ((dx % 48 == 0 || dy % 40 == 0) && x > 32 && x < 447 && y > 24 && y < 245)
        return Rgb565(18, 46, 62);
    if (y > 216 && y < 223 && x > 68 && x < 164 && x % 12 < 7) return Rgb565(50, 99, 104);
    if ((x * 149 + y * 53) % 1823 == 7) return Rgb565(99, 139, 153);
    return Rgb565(8, 23, 38);
}

inline std::vector<std::uint8_t> Marker(std::uint16_t color) {
    return Image(37, 37, [=](unsigned x, unsigned y) -> std::uint16_t {
        const int distance = std::abs(static_cast<int>(x) - 18) + std::abs(static_cast<int>(y) - 18);
        if (distance > 18) return 0;
        if (distance >= 16) return Rgb565(205, 228, 231);
        return color;
    });
}

inline std::vector<std::uint8_t> Pulse() {
    std::vector<std::uint8_t> pulse;
    constexpr unsigned samples = 3000;
    for (unsigned t = 0; t < samples; ++t) {
        const int phase = t % 72;
        const auto amplitude = (phase < 36 ? phase - 18 : 54 - phase) * static_cast<int>(samples - t) / 10;
        Big(pulse, static_cast<std::uint16_t>(amplitude), 2);
    }
    return pulse;
}

inline std::vector<std::uint8_t> EncodeText(std::string_view lua) {
    // Standard bstree format. Encode the original Lua in ordinary bounded
    // literal tokens followed by the published end-of-stream token.
    std::vector<std::uint8_t> stream;
    unsigned bits = 0;
    const auto bit = [&](unsigned value) {
        if (bits % 8 == 0) stream.push_back(0);
        stream.back() |= (value & 1) << (7 - bits++ % 8);
    };
    const auto byte = [&](unsigned value) {
        for (unsigned shift = 8; shift > 0;) bit(value >> --shift);
    };
    while (!lua.empty()) {
        for (unsigned i = 0; i < 3; ++i) bit(1); // literal token
        if (bits % 8 == 0) bit(0); // aligned literals skip one bit
        const auto count = std::min<std::size_t>(lua.size(), 480);
        for (const auto ch : lua.substr(0, count)) byte(static_cast<unsigned char>(ch));
        byte(0);
        lua.remove_prefix(count);
    }
    for (const auto ch : std::string_view("11011111111111001001011")) bit(ch == '1');
    return stream;
}

inline void Entry(std::vector<std::uint8_t>& tar, std::string_view name, std::span<const std::uint8_t> contents) {
    std::array<std::uint8_t, 512> header{};
    assert(name.size() < 100);
    std::copy(name.begin(), name.end(), header.begin());
    const auto octal = [&](unsigned at, unsigned length, std::size_t value) {
        while (length > 1) {
            header[at + --length - 1] = '0' + (value & 7);
            value >>= 3;
        }
        assert(value == 0);
    };
    octal(100, 8, 0644);
    octal(108, 8, 0);
    octal(116, 8, 0);
    octal(124, 12, contents.size());
    octal(136, 12, 0);
    std::fill_n(header.begin() + 148, 8, ' ');
    header[156] = '0';
    std::size_t sum = 0;
    for (const auto value : header) sum += value;
    octal(148, 7, sum);
    header[154] = 0;
    tar.insert(tar.end(), header.begin(), header.end());
    tar.insert(tar.end(), contents.begin(), contents.end());
    tar.resize((tar.size() + 511) & ~std::size_t{511});
}
} // namespace GwFixture

inline std::vector<std::uint8_t> DiagnosticGw() {
    // Orbital Survey. Steer the probe between three measurement lanes. The
    // right-hand signal gives a positive lock, which the game remembers.
    constexpr std::string_view game = R"lua(
local display = system.newimage()
display.picture.data = system.loadbin("scope.rle")
system.setbackground(display.picture)
display.visible = false
local probe = system.newimage()
probe.picture.data = system.loadbin("probe.rle")
local lockedProbe = system.newimage()
lockedProbe.picture.data = system.loadbin("lock.rle")
local tone = system.newsound()
tone.data = system.loadbin("pulse.pcm")
if not system.issoundactive() then system.resumesounds() end
local input = {}
local lanes = { 128, 240, 352 }
local lane = 2
local locked = system.loadvalue("survey-lock") == true
local left, right, scan, tap = false, false, false, false
return function()
  system.inputstate(input)
  if input.left and not left and lane > 1 then lane = lane - 1 end
  if input.right and not right and lane < 3 then lane = lane + 1 end
  if input["left/2"] then lane = 1 end
  if input["right/2"] then lane = 3 end
  if input.pointer_pressed and not tap then
    if input.pointer_x < 184 then lane = 1
    elseif input.pointer_x > 296 then lane = 3
    else lane = 2 end
  end
  if input.b and not scan and lane == 3 then
    locked = true
    system.savevalue("survey-lock", true)
    system.playsound(tone, -1)
  end
  left, right, scan, tap = input.left, input.right, input.b, input.pointer_pressed
  probe.left, probe.top = lanes[lane] - 18, 113
  lockedProbe.left, lockedProbe.top = probe.left, probe.top
  probe.visible, lockedProbe.visible = not locked, locked
  return true
end
)lua";
    using namespace GwFixture;
    std::vector<std::uint8_t> tar;
    Entry(tar, "main.bs", EncodeText(game));
    Entry(tar, "scope.rle", Image(kGwWidth, kGwHeight, Scope));
    Entry(tar, "probe.rle", Marker(kWarm));
    Entry(tar, "lock.rle", Marker(kLocked));
    Entry(tar, "pulse.pcm", Pulse());
    tar.resize(tar.size() + 1024);
    return tar;
}

inline void WriteGwFixture(const std::filesystem::path& path) {
    const auto bytes = DiagnosticGw();
    std::filesystem::create_directories(path.parent_path());
    std::ofstream file(path, std::ios::binary);
    file.write(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    assert(file.good());
}
} // namespace Nightshade::Retro::Test
