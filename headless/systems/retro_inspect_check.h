// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "retro_session.h"
#include <cassert>
#include <filesystem>
#include <iostream>

namespace Nightshade::Retro::Test {
inline void CheckInspection(Api api, Launch launch) {
    struct QuietHost : Host {
        void Video(const Frame&) override { assert(false); }
        void Audio(std::span<const std::int16_t>, double) override { assert(false); }
        void PollInput() override { assert(false); }
        std::int16_t Input(unsigned, unsigned, unsigned, unsigned) override { assert(false); return 0; }
    } host;
    // Missing media/BIOS and a nonexistent save folder cannot prevent configuration.
    launch.game_path += ".absent";
    launch.save_directory += "/inspection-only/saves";
    launch.system_directory += "/inspection-only/bios";
    launch.settings_directory = launch.save_directory + "-config";
    api.load_game = [](const retro_game_info*) { assert(false); return false; };
    api.unload_game = [] { assert(false); };
    api.run = [] { assert(false); };
    api.get_memory_data = [](unsigned) -> void* { assert(false); return nullptr; };
    api.get_memory_size = [](unsigned) { assert(false); return std::size_t{0}; };
    if (api.save_files) api.save_files = [] { assert(false); };
    Session session(host);
    assert(session.InspectOptions(api, launch));
    const auto options = session.Options();
    assert(!options.empty() && !session.Run());
    assert(!std::filesystem::exists(launch.save_directory));
    assert(!std::filesystem::exists(launch.system_directory));
    assert(!std::filesystem::exists(launch.settings_directory));
    const auto& option = options.front();
    assert(!option.values.empty());
    const auto value = option.values.back().value;
    assert(session.SaveOption(option.key, value));
    assert(session.InspectOptions(api, launch));
    assert(session.Options().front().next_launch == value && session.Options().front().selected == value);
    assert(session.ResetOptions() && session.Close());
    assert(!std::filesystem::exists(launch.save_directory));
    assert(!std::filesystem::exists(launch.system_directory));
    std::cout << "PASS: " << launch.core_id << " metadata and settings persistence without game/BIOS/save access or frame execution\n";
}
}
