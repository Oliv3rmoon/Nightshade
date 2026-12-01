// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "retro_session.h"
#include "ps5_pad.hpp"
#include "../button_mapping.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <optional>

namespace Nightshade::Retro {
struct PixelRect {
    unsigned x, y, width, height;
};

// Keep the image inside the same 16:9 canvas as the pause overlay. Place its
// edges on physical pixel boundaries even when that canvas has a fractional scale.
inline constexpr std::optional<PixelRect> IntegerFrameBounds(unsigned width, unsigned height,
                                                               unsigned surface_width, unsigned surface_height) {
    if (!width || !height) return std::nullopt;
    const auto available_width = std::min<std::uint64_t>(surface_width, std::uint64_t{surface_height} * 16 / 9);
    const auto available_height = std::min<std::uint64_t>(surface_height, std::uint64_t{surface_width} * 9 / 16);
    const auto multiplier = static_cast<unsigned>(std::min(available_width / width, available_height / height));
    if (!multiplier) return std::nullopt;
    const auto w = width * multiplier, h = height * multiplier;
    return PixelRect{(surface_width - w) / 2, (surface_height - h) / 2, w, h};
}

// The native renderer and host checks use the same pitch-aware conversion.
inline bool ConvertFrame(const Frame& frame, std::vector<std::uint8_t>& rgba) {
    const auto bpp = frame.format == RETRO_PIXEL_FORMAT_XRGB8888 ? 4u : 2u;
    if (!frame.pixels || frame.pixels == RETRO_HW_FRAME_BUFFER_VALID || !frame.width || !frame.height ||
        frame.width > 4096 || frame.height > 4096 || frame.pitch < frame.width * bpp || frame.pitch > (1u << 20) ||
        (frame.format != RETRO_PIXEL_FORMAT_XRGB8888 && frame.format != RETRO_PIXEL_FORMAT_RGB565 &&
         frame.format != RETRO_PIXEL_FORMAT_0RGB1555)) return false;
    rgba.resize(static_cast<std::size_t>(frame.width) * frame.height * 4);
    for (unsigned y = 0; y < frame.height; ++y) {
        const auto* row = static_cast<const std::uint8_t*>(frame.pixels) + y * frame.pitch;
        for (unsigned x = 0; x < frame.width; ++x) {
            auto* pixel = rgba.data() + (static_cast<std::size_t>(y) * frame.width + x) * 4;
            if (bpp == 4) {
                std::uint32_t value; std::memcpy(&value, row + x * 4, 4);
                pixel[0] = (value >> 16) & 255; pixel[1] = (value >> 8) & 255; pixel[2] = value & 255;
            } else {
                std::uint16_t value; std::memcpy(&value, row + x * 2, 2);
                const bool six = frame.format == RETRO_PIXEL_FORMAT_RGB565;
                const unsigned r = (value >> (six ? 11 : 10)) & 31;
                const unsigned g = (value >> 5) & (six ? 63 : 31);
                const unsigned b = value & 31;
                pixel[0] = (r << 3) | (r >> 2);
                pixel[1] = six ? ((g << 2) | (g >> 4)) : ((g << 3) | (g >> 2));
                pixel[2] = (b << 3) | (b >> 2);
            }
            pixel[3] = 255;
        }
    }
    return true;
}

// Stateful stereo interpolation to the native 48 kHz mixer. Fractional position
// survives callback boundaries, including cores that emit one sample at a time.
class Resampler {
public:
    void Reset() { started_ = false; rate_ = 0; until_ = 0; }
    bool Convert(std::span<const std::int16_t> samples, double rate, std::vector<float>& output) {
        output.clear();
        if (samples.size() % 2 || samples.size() > 131072 || !std::isfinite(rate) || rate < 8000 || rate > 384000) return false;
        if (rate != rate_) { Reset(); rate_ = rate; }
        const double step = rate / 48000.0;
        for (std::size_t i = 0; i < samples.size(); i += 2) {
            const float left = samples[i] / 32768.0f, right = samples[i + 1] / 32768.0f;
            if (!started_) {
                output.push_back(left); output.push_back(right);
                started_ = true; until_ = step;
            } else {
                until_ -= 1;
                while (until_ <= 0) {
                    const float fraction = static_cast<float>(1 + until_);
                    output.push_back(previous_[0] + (left - previous_[0]) * fraction);
                    output.push_back(previous_[1] + (right - previous_[1]) * fraction);
                    until_ += step;
                }
            }
            previous_[0] = left; previous_[1] = right;
        }
        return true;
    }
private:
    float previous_[2]{};
    double rate_ = 0, until_ = 0;
    bool started_ = false;
};

inline constexpr ps5::pad::ButtonMask PadMask(int button) {
    using namespace ps5::pad;
    constexpr ButtonMask masks[]{kButtonCross, kButtonCircle, kButtonSquare, kButtonTriangle,
        kButtonL1, kButtonR1, kButtonL2, kButtonR2, kButtonL3, kButtonR3, kButtonOptions,
        kButtonCreate, kButtonTouchPad};
    return button >= 0 && button < Eden::kPadButtons ? masks[button] : 0;
}
inline constexpr const char* PadButtonName(int button) {
    constexpr const char* names[]{"Cross", "Circle", "Square", "Triangle", "L1", "R1", "L2", "R2",
                                  "L3", "R3", "Options", "Create", "Touchpad"};
    return button >= 0 && button < Eden::kPadButtons ? names[button] : "?";
}
inline std::int16_t Analog(const ps5::pad::Data& pad, unsigned index, unsigned id) {
    if (!ps5::pad::is_usable(pad) || index > RETRO_DEVICE_INDEX_ANALOG_RIGHT || id > RETRO_DEVICE_ID_ANALOG_Y) return 0;
    const auto stick = index == RETRO_DEVICE_INDEX_ANALOG_LEFT ? pad.left_stick : pad.right_stick;
    const int value = (id == RETRO_DEVICE_ID_ANALOG_X ? stick.x : stick.y) - 128;
    return static_cast<std::int16_t>(value * 32767 / (value < 0 ? 128 : 127));
}
inline std::int16_t TouchPointer(const ps5::pad::Data& pad, const ps5::pad::TouchpadInformation& info,
                                 unsigned id, bool right_half = false, bool bottom_half = false,
                                 unsigned index = 0, unsigned max_contacts = 1) {
    if (!ps5::pad::is_usable(pad) || !pad.touch.count || pad.touch.count > pad.touch.points.size() ||
        info.resolution_x < 2 || info.resolution_y < 2) return 0;
    const auto count = std::min<unsigned>(pad.touch.count, max_contacts);
    if (index >= count) return 0;
    if (id == RETRO_DEVICE_ID_POINTER_PRESSED) return 1;
    if (id == RETRO_DEVICE_ID_POINTER_COUNT) return index ? 0 : static_cast<std::int16_t>(count);
    if (id != RETRO_DEVICE_ID_POINTER_X && id != RETRO_DEVICE_ID_POINTER_Y) return 0;
    const bool x = id == RETRO_DEVICE_ID_POINTER_X;
    const auto limit = static_cast<unsigned>(x ? info.resolution_x : info.resolution_y) - 1;
    const auto coordinate = std::min<unsigned>(x ? pad.touch.points[index].x : pad.touch.points[index].y, limit);
    const bool half = x ? right_half : bottom_half;
    return static_cast<std::int16_t>(static_cast<int>(coordinate * (half ? 32767u : 65534u) / limit) - (half ? 0 : 32767));
}
inline std::int16_t VitaPointer(const ps5::pad::Data& pad, const ps5::pad::TouchpadInformation& info,
                               unsigned index, unsigned id) {
    return TouchPointer(pad, info, id, false, false, index, pad.touch.points.size());
}
// Map the whole physical touchpad onto the DS lower screen in either of the
// two native layouts. The core receives coordinates over its full frame.
inline std::int16_t DSPointer(const ps5::pad::Data& pad, const ps5::pad::TouchpadInformation& info,
                              unsigned width, unsigned height, unsigned id) {
    const bool vertical = width == 256 && height == 384;
    const bool horizontal = width == 512 && height == 192;
    if (!vertical && !horizontal) return 0;
    return TouchPointer(pad, info, id, horizontal, vertical);
}
inline std::uint16_t Joypad(const ps5::pad::Data& pad, const Eden::ButtonMapping& mapping = Eden::kDefaultMapping) {
    using namespace ps5::pad;
    if (!is_usable(pad)) return 0;
    std::uint16_t result = 0;
    constexpr unsigned ids[]{RETRO_DEVICE_ID_JOYPAD_A, RETRO_DEVICE_ID_JOYPAD_B,
        RETRO_DEVICE_ID_JOYPAD_X, RETRO_DEVICE_ID_JOYPAD_Y, RETRO_DEVICE_ID_JOYPAD_L,
        RETRO_DEVICE_ID_JOYPAD_R, RETRO_DEVICE_ID_JOYPAD_L2, RETRO_DEVICE_ID_JOYPAD_R2,
        RETRO_DEVICE_ID_JOYPAD_START, RETRO_DEVICE_ID_JOYPAD_SELECT,
        RETRO_DEVICE_ID_JOYPAD_L3, RETRO_DEVICE_ID_JOYPAD_R3};
    for (int i = 0; i < Eden::kGameButtons; ++i)
        if (pad.buttons & PadMask(mapping[i])) result |= 1u << ids[i];
    // Keep Nightshade's Create-as-Minus fallback when Create is not otherwise mapped.
    if (Eden::MappedTo(mapping, Eden::pad_create) < 0 && (pad.buttons & kButtonCreate))
        result |= 1u << RETRO_DEVICE_ID_JOYPAD_SELECT;
    const std::pair<ButtonMask, unsigned> directions[]{
        {kButtonUp, RETRO_DEVICE_ID_JOYPAD_UP}, {kButtonDown, RETRO_DEVICE_ID_JOYPAD_DOWN},
        {kButtonLeft, RETRO_DEVICE_ID_JOYPAD_LEFT}, {kButtonRight, RETRO_DEVICE_ID_JOYPAD_RIGHT}};
    for (const auto& [button, id] : directions) if (pad.buttons & button) result |= 1u << id;
    if (pad.left_stick.x < 64) result |= 1u << RETRO_DEVICE_ID_JOYPAD_LEFT;
    if (pad.left_stick.x > 192) result |= 1u << RETRO_DEVICE_ID_JOYPAD_RIGHT;
    if (pad.left_stick.y < 64) result |= 1u << RETRO_DEVICE_ID_JOYPAD_UP;
    if (pad.left_stick.y > 192) result |= 1u << RETRO_DEVICE_ID_JOYPAD_DOWN;
    // Opposite directions together are undefined on these handhelds.
    for (const auto& pair : {std::pair{RETRO_DEVICE_ID_JOYPAD_LEFT, RETRO_DEVICE_ID_JOYPAD_RIGHT},
                           std::pair{RETRO_DEVICE_ID_JOYPAD_UP, RETRO_DEVICE_ID_JOYPAD_DOWN}}) {
        const auto both = (1u << pair.first) | (1u << pair.second);
        if ((result & both) == both) result &= ~both;
    }
    return result;
}
} // namespace Nightshade::Retro
