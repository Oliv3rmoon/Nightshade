// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "retro_session.h"

namespace Nightshade::Retro {
// melonDS DS registers options only inside LoadGame, and set_environment creates
// directories. These setup controls are an explicit frontend adapter for the
// pinned core. The real-core check verifies every value/default against live metadata.
// Full dynamic options remain available in pause/recovery after a launch attempt.
inline std::vector<CoreOption> DSPrelaunchOptions() {
    return {
        {"melonds_console_mode", "Console mode", "Choose the emulated console. DSi requires your BIOS, firmware and NAND files.", "System", "auto", {}, {},
         {{"auto", "Auto"}, {"ds", "DS"}, {"dsi", "DSi (experimental)"}}},
        {"melonds_sysfile_mode", "DS BIOS and firmware", "Use your own DS system files, or the core's built-in replacements. DSi always needs native files.", "System", "native", {}, {},
         {{"native", "Native"}, {"builtin", "Built-in"}}},
        {"melonds_boot_mode", "Boot mode", "Direct starts the game immediately. Native opens the console menu and requires your system files.", "System", "direct", {}, {},
         {{"direct", "Direct"}, {"native", "Native"}}},
        {"melonds_firmware_language", "In-game language", "Sets the emulated console language for the next launch. The game must include and support the selected language.", "Language", "auto", {}, {},
         {{"auto", "Use host"}, {"en", "English"}, {"ja", "Japanese"}, {"fr", "French"}, {"de", "German"}, {"it", "Italian"}, {"es", "Spanish"}, {"default", "Use firmware setting"}}},
        {"melonds_jit_enable", "CPU JIT", "Use the core's native-code recompiler, or its interpreter. Applies next launch.", "Processor", "enabled", {}, {},
         {{"disabled", "Disabled"}, {"enabled", "Enabled"}}},
        {"melonds_touch_mode", "Stylus input", "Auto switches between the controller's right stick and touchpad. Pointer uses the touchpad. Joystick uses the right stick.", "Controls", "auto", {}, {},
         {{"joystick", "Joystick"}, {"touch", "Pointer"}, {"auto", "Auto"}}},
        {"melonds_audio_interpolation", "Sound interpolation", "Smooths the sound between samples. None matches the original DS hardware.", "Audio", "disabled", {}, {},
         {{"disabled", "None"}, {"linear", "Linear"}, {"cosine", "Cosine"}, {"cubic", "Cubic"}, {"gaussian", "Gaussian"}}}
    };
}
}
