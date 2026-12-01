// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#include "presentation.h"
#include "core_activity.h"
#include "pause_menu_access.h"
#include "../settings_store.h"
#include <cassert>
#include <filesystem>
#include <iostream>

int main(int argc, char** argv) {
    using namespace Nightshade::Retro;
    using namespace Nightshade::Systems;
    assert(argc == 2);
    std::vector<std::uint8_t> rgba;
    const std::uint16_t rgb565[]{0xf800, 0x07e0, 0xdead, 0x001f, 0xffff, 0xbeef};
    assert(ConvertFrame({rgb565, 2, 2, 6, RETRO_PIXEL_FORMAT_RGB565}, rgba));
    assert((rgba == std::vector<std::uint8_t>{255,0,0,255, 0,255,0,255, 0,0,255,255, 255,255,255,255}));
    const std::uint16_t rgb555[]{0x7c00, 0x03e0, 0x001f};
    assert(ConvertFrame({rgb555, 3, 1, 6, RETRO_PIXEL_FORMAT_0RGB1555}, rgba));
    assert(rgba[0] == 255 && rgba[5] == 255 && rgba[10] == 255);
    const std::uint32_t rgb888[]{0x00123456, 0xffffffff};
    assert(ConvertFrame({rgb888, 1, 1, 8, RETRO_PIXEL_FORMAT_XRGB8888}, rgba));
    assert((rgba == std::vector<std::uint8_t>{0x12, 0x34, 0x56, 255}));
    assert(!ConvertFrame({rgb888, 4097, 1, 20000, RETRO_PIXEL_FORMAT_XRGB8888}, rgba));
    assert(!ConvertFrame({rgb888, 2, 1, 4, RETRO_PIXEL_FORMAT_XRGB8888}, rgba));

    const auto assert_rect = [](const auto& bounds, unsigned x, unsigned y, unsigned w, unsigned h) {
        assert(bounds && bounds->x == x && bounds->y == y && bounds->width == w && bounds->height == h);
    };
    assert_rect(IntegerFrameBounds(320, 240, 1920, 1080), 320, 60, 1280, 960);
    assert_rect(IntegerFrameBounds(256, 224, 1280, 720), 256, 24, 768, 672);
    assert_rect(IntegerFrameBounds(256, 224, 1279, 721), 255, 24, 768, 672);
    assert_rect(IntegerFrameBounds(320, 240, 1280, 1024), 160, 152, 960, 720);
    assert_rect(IntegerFrameBounds(256, 384, 1280, 720), 512, 168, 256, 384);
    assert_rect(IntegerFrameBounds(512, 192, 1280, 720), 128, 168, 1024, 384);
    assert_rect(IntegerFrameBounds(1280, 720, 1280, 720), 0, 0, 1280, 720);
    assert(!IntegerFrameBounds(1281, 720, 1280, 720));
    assert(!IntegerFrameBounds(1280, 721, 1280, 1024)); // outside the pause canvas
    assert(!IntegerFrameBounds(0, 240, 1920, 1080));
    assert(!IntegerFrameBounds(320, 240, 1920, 0));

    for (const auto rate : {8000.0, 32768.0, 44100.0, 48000.0, 131072.0, 384000.0}) {
        const std::size_t count = 8192;
        std::vector<std::int16_t> pcm(count * 2);
        for (std::size_t i = 0; i < count; ++i) {
            pcm[2*i] = static_cast<std::int16_t>(std::sin(i * .03) * 30000);
            pcm[2*i+1] = -pcm[2*i];
        }
        Resampler whole, split;
        std::vector<float> a, b, piece;
        assert(whole.Convert(pcm, rate, a));
        for (std::size_t i = 0; i < pcm.size(); i += 2) {
            assert(split.Convert({pcm.data()+i, 2}, rate, piece));
            b.insert(b.end(), piece.begin(), piece.end());
        }
        assert(a == b); // no phase jump at any callback boundary
        const auto expected = static_cast<std::size_t>(std::floor((count-1)*48000.0/rate) + 1);
        assert(a.size()/2 == expected);
        for (std::size_t i = 0; i < a.size(); i += 2) assert(std::abs(a[i] + a[i+1]) < 0.00001f);
    }
    Resampler invalid; std::vector<float> output;
    const std::int16_t mono[]{1};
    assert(!invalid.Convert(mono, 48000, output));
    assert(!invalid.Convert({}, 0, output));
    using namespace ps5::pad;
    auto pad = neutral_data();
    pad.connected = 1; pad.buttons = kButtonCross | kButtonOptions | kButtonCreate;
    assert(Joypad(pad) == ((1u << RETRO_DEVICE_ID_JOYPAD_B) | (1u << RETRO_DEVICE_ID_JOYPAD_START) |
                           (1u << RETRO_DEVICE_ID_JOYPAD_SELECT)));
    const auto remapped = Eden::Assign(Eden::kDefaultMapping, Eden::game_a, Eden::pad_cross);
    assert(Joypad(pad, remapped) & (1u << RETRO_DEVICE_ID_JOYPAD_A));
    assert(!(Joypad(pad, remapped) & (1u << RETRO_DEVICE_ID_JOYPAD_B)));
    pad.buttons |= kButtonIntercepted; assert(Joypad(pad) == 0);
    pad.buttons = kButtonLeft | kButtonRight; assert(Joypad(pad) == 0);
    pad.buttons = 0; pad.left_stick = {0,128}; assert(Joypad(pad) == (1u << RETRO_DEVICE_ID_JOYPAD_LEFT));
    pad.connected = 0; assert(Joypad(pad) == 0);
    pad = neutral_data(); pad.connected = 1;
    for (unsigned raw = 0; raw < 256; ++raw) {
        pad.right_stick.x = raw;
        const auto value = Analog(pad, RETRO_DEVICE_INDEX_ANALOG_RIGHT, RETRO_DEVICE_ID_ANALOG_X);
        assert(value >= -32767 && value <= 32767);
        if (raw == 0) assert(value == -32767);
        if (raw == 128) assert(value == 0);
        if (raw == 255) assert(value == 32767);
    }
    assert(Analog(pad, 2, 0) == 0 && Analog(pad, 1, 2) == 0);
    TouchpadInformation touch_info{}; touch_info.resolution_x=1920; touch_info.resolution_y=942;
    pad.touch.count=1; pad.touch.points[0].x=0; pad.touch.points[0].y=0;
    assert(TouchPointer(pad, touch_info, RETRO_DEVICE_ID_POINTER_X) == -32767);
    assert(TouchPointer(pad, touch_info, RETRO_DEVICE_ID_POINTER_Y) == -32767);
    assert(DSPointer(pad,touch_info,256,384,RETRO_DEVICE_ID_POINTER_X)==-32767);
    assert(DSPointer(pad,touch_info,256,384,RETRO_DEVICE_ID_POINTER_Y)==0);
    assert(DSPointer(pad,touch_info,512,192,RETRO_DEVICE_ID_POINTER_X)==0);
    assert(DSPointer(pad,touch_info,512,192,RETRO_DEVICE_ID_POINTER_Y)==-32767);
    pad.touch.points[0].x=1919; pad.touch.points[0].y=941;
    assert(TouchPointer(pad, touch_info, RETRO_DEVICE_ID_POINTER_X) == 32767);
    assert(TouchPointer(pad, touch_info, RETRO_DEVICE_ID_POINTER_Y) == 32767);
    assert(TouchPointer(pad, touch_info, RETRO_DEVICE_ID_POINTER_PRESSED) == 1);
    assert(DSPointer(pad,touch_info,256,384,RETRO_DEVICE_ID_POINTER_X)==32767);
    assert(DSPointer(pad,touch_info,512,192,RETRO_DEVICE_ID_POINTER_Y)==32767);
    assert(DSPointer(pad,touch_info,512,192,RETRO_DEVICE_ID_POINTER_PRESSED)==1);
    pad.touch.count=0; assert(DSPointer(pad,touch_info,512,192,RETRO_DEVICE_ID_POINTER_PRESSED)==0);
    assert(TouchPointer(pad, touch_info, RETRO_DEVICE_ID_POINTER_PRESSED) == 0);
    pad.touch.count=3; assert(DSPointer(pad,touch_info,512,192,RETRO_DEVICE_ID_POINTER_PRESSED)==0);
    pad.touch.count=1; pad.connected=0;
    assert(Analog(pad,1,0)==0 && DSPointer(pad,touch_info,512,192,RETRO_DEVICE_ID_POINTER_PRESSED)==0);

    pad.connected = 1;
    pad.touch.count = 2;
    pad.touch.points[0] = {0, 0, 0, {}};
    pad.touch.points[1] = {1920, 942, 1, {}};
    assert(TouchPointer(pad, touch_info, RETRO_DEVICE_ID_POINTER_COUNT) == 1);
    assert(VitaPointer(pad, touch_info, 0, RETRO_DEVICE_ID_POINTER_COUNT) == 2);
    assert(VitaPointer(pad, touch_info, 0, RETRO_DEVICE_ID_POINTER_X) == -32767);
    assert(VitaPointer(pad, touch_info, 0, RETRO_DEVICE_ID_POINTER_Y) == -32767);
    assert(VitaPointer(pad, touch_info, 1, RETRO_DEVICE_ID_POINTER_X) == 32767);
    assert(VitaPointer(pad, touch_info, 1, RETRO_DEVICE_ID_POINTER_Y) == 32767);
    assert(VitaPointer(pad, touch_info, 1, RETRO_DEVICE_ID_POINTER_PRESSED) == 1);
    assert(VitaPointer(pad, touch_info, 2, RETRO_DEVICE_ID_POINTER_PRESSED) == 0);
    pad.touch.count = 1;
    assert(VitaPointer(pad, touch_info, 0, RETRO_DEVICE_ID_POINTER_COUNT) == 1);
    assert(VitaPointer(pad, touch_info, 1, RETRO_DEVICE_ID_POINTER_PRESSED) == 0);
    pad.buttons = kButtonIntercepted;
    assert(VitaPointer(pad, touch_info, 0, RETRO_DEVICE_ID_POINTER_PRESSED) == 0);
    pad.buttons = 0;
    touch_info.resolution_x = 1;
    assert(VitaPointer(pad, touch_info, 0, RETRO_DEVICE_ID_POINTER_PRESSED) == 0);

    const PauseMenuAccess normal;
    const PauseMenuAccess larger{true, false, false};
    const PauseMenuAccess contrasted{false, true, false};
    const PauseMenuAccess still{false, false, true};
    assert(normal.Grown(24) == 24 && normal.PanelAlpha(.82f) == .82f && normal.FocusWidth() == 0);
    assert(std::abs(larger.Grown(24) - 27.6f) < .001f && larger.PanelAlpha(.82f) == .82f);
    assert(contrasted.Grown(24) == 24 && contrasted.PanelAlpha(.82f) == 1 && contrasted.FocusWidth() == 4);
    PauseHelpMotion help;
    help.Step(0, 0, false);
    assert(help.Mix(0) == 1 && help.Mix(1) == 0);
    auto single_step = help;
    help.Step(1, 0.05f, false);
    help.Step(1, 0.05f, false);
    single_step.Step(1, 0.1f, false);
    assert(std::abs(help.Mix(1) - single_step.Mix(1)) < .001f);
    const float uncollapsed = help.Mix(0);
    help.Step(0, 0, false);
    assert(help.Mix(0) == uncollapsed && help.Mix(2) == 0);
    help.Step(3, 0, still.still);
    assert(help.Mix(3) == 1 && help.Mix(0) == 0);
    const std::array row_heights{68.0f, 68.0f, 124.0f, 68.0f};
    const auto lower = KeepPauseRowVisible(row_heights, 2, 168, 0);
    assert(lower.height == 328 && lower.scroll == 92);
    assert(KeepPauseRowVisible(row_heights, 0, 168, lower.scroll).scroll == 0);
    assert(KeepPauseRowVisible(row_heights, 3, 168, lower.scroll).scroll == 160);
    assert(KeepPauseRowVisible(row_heights, 2, 400, lower.scroll).scroll == 0);
    CoreActivity activity;
    activity.Frame();
    activity.Audio(std::array<std::int16_t, 2>{10000, 10000});
    assert(activity.Phase(true, normal.still) > 0 && activity.Phase(true, still.still) == 0);
    assert(activity.Glow(true, contrasted.still) > activity.Glow(true, still.still));

    const std::string file = (std::filesystem::path(argv[1]) / "settings.json").string();
    std::filesystem::create_directories(argv[1]);
    const auto key = Key({System::gb, "usb", "Collection/Diagnostics.gb"});
    assert(!Eden::ValidRomPath(key)); // a typed identity never becomes a Switch filesystem path
    assert(Eden::SaveLastGame(key, file) && Eden::LoadLastGame(file) == key);
    assert(Eden::SaveRecentGame("Game.nsp", file) && Eden::SaveRecentGame(key, file));
    assert((Eden::LoadRecentGames(file) == std::vector<std::string>{key, "Game.nsp"}));
    assert(!Eden::SaveLastGame("nightshade-system:gb:usb:../secret.gb", file));
    assert(!Eden::SaveRecentGame("nightshade-system:unknown:usb:game.gb", file));
    assert(Eden::LoadLastGame(file) == key);
    std::cout << "PASS: pitched video formats, exact integer pixel bounds and Fit fallback, continuous stereo resampling, controller mapping, "
                 "pause accessibility, mixed history and path separation\n";
}
