// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
// Exercise the real session through the libretro environment contract. No game or firmware assets.
#include "retro_session.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cassert>
#include <filesystem>
#include <fstream>
#include <iostream>

using namespace Nightshade::Retro;
namespace fs = std::filesystem;
namespace {
retro_environment_t environment;
unsigned registration = 0, display_updates = 0;
bool reject_load = false;
std::string value_on_load;
retro_core_option_definition v1[]{
    {"test_mode", "CPU mode", "Choose the emulated CPU mode.", {{"fast", "Fast"}, {"accurate", "Accurate"}}, "accurate"},
    {"test_video", "Video filter", "Choose a filter.", {{"off", nullptr}, {"on", "Enabled"}}, "off"},
    {}};
retro_core_option_v2_category categories[]{{"cpu", "Processor", "CPU options"}, {"video", "Picture", "Video options"}, {}};
retro_core_option_v2_definition v2[]{
    {"test_mode", "CPU mode", nullptr, "Choose the emulated CPU mode.", nullptr, "cpu", {{"fast", "Fast"}, {"accurate", "Accurate"}}, "accurate"},
    {"test_video", "Video filter", nullptr, "Choose a filter.", nullptr, "video", {{"off", nullptr}, {"on", "Enabled"}}, "off"},
    {}};
std::string Current(const char* key = "test_mode") {
    retro_variable value{key, nullptr}; assert(environment(RETRO_ENVIRONMENT_GET_VARIABLE, &value));
    assert(value.value); return value.value;
}
bool Changed() { bool changed = false; assert(environment(RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE, &changed)); return changed; }
void Register() {
    unsigned version = 0; assert(environment(RETRO_ENVIRONMENT_GET_CORE_OPTIONS_VERSION, &version) && version == 2);
    if (registration == 0) {
        retro_variable legacy[]{{"test_mode", "CPU mode; accurate|fast"}, {"test_video", "Video filter; off|on"}, {}};
        assert(environment(RETRO_ENVIRONMENT_SET_VARIABLES, legacy));
    } else if (registration == 1) assert(environment(RETRO_ENVIRONMENT_SET_CORE_OPTIONS, v1));
    else if (registration == 2) {
        retro_core_options_intl intl{v1, nullptr}; assert(environment(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_INTL, &intl));
    } else {
        retro_core_options_v2 options{categories, v2};
        if (registration == 3) assert(environment(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_V2, &options));
        else { retro_core_options_v2_intl intl{&options, nullptr}; assert(environment(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_V2_INTL, &intl)); }
    }
}
bool UpdateDisplay() {
    ++display_updates;
    retro_core_option_display display{"test_video", Current() == "accurate"};
    return environment(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY, &display);
}
Api FakeCore() {
    Api api;
    api.api_version = []() -> unsigned { return RETRO_API_VERSION; };
    api.set_environment = [](retro_environment_t callback) { environment = callback; Register(); };
    api.init = [] { retro_core_options_update_display_callback callback{UpdateDisplay}; assert(environment(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_UPDATE_DISPLAY_CALLBACK, &callback)); };
    api.deinit = [] {};
    api.set_video_refresh = [](retro_video_refresh_t) {};
    api.set_audio_sample = [](retro_audio_sample_t) {};
    api.set_audio_sample_batch = [](retro_audio_sample_batch_t) {};
    api.set_input_poll = [](retro_input_poll_t) {};
    api.set_input_state = [](retro_input_state_t) {};
    api.get_system_info = [](retro_system_info* info) { *info = {"Original test core", "1", "rom", false, false}; };
    api.get_system_av_info = [](retro_system_av_info* av) { *av = {{160,144,160,144,0}, {60,44100}}; };
    api.set_controller_port_device = [](unsigned, unsigned) {};
    api.load_game = [](const retro_game_info*) { value_on_load = Current(); return !reject_load; };
    api.unload_game = [] {};
    api.run = [] {};
    api.reset = [] {};
    api.serialize_size = [] { return std::size_t{0}; };
    api.serialize = [](void*, std::size_t) { return false; };
    api.unserialize = [](const void*, std::size_t) { return false; };
    api.get_memory_data = [](unsigned) -> void* { return nullptr; };
    api.get_memory_size = [](unsigned) { return std::size_t{0}; };
    return api;
}
struct TestHost : Host {
    unsigned warnings = 0;
    void Video(const Frame&) override {}
    void Audio(std::span<const std::int16_t>, double) override {}
    void PollInput() override {}
    std::int16_t Input(unsigned, unsigned, unsigned, unsigned) override { return 0; }
    void Notification(const std::string&) override { ++warnings; }
};
std::string Read(const fs::path& path) {
    std::ifstream input(path, std::ios::binary); assert(input);
    return {std::istreambuf_iterator<char>(input), {}};
}
void Write(const fs::path& path, const std::string& text) {
    std::ofstream output(path, std::ios::binary); output << text; assert(output.good());
}
CoreOption Option(const Session& session, std::string_view key, OptionScope scope = OptionScope::game) {
    const auto options = session.Options(scope);
    const auto found = std::find_if(options.begin(), options.end(), [key](const auto& option) { return option.key == key; });
    assert(found != options.end() && "missing option in fixture");
    return *found;
}
void CheckSystemDefaults(const fs::path& base, const Api& api, TestHost& host, Launch launch) {
    using Nightshade::Systems::Key;
    using Nightshade::Systems::System;
    constexpr char scaling[] = "nightshade_picture_scale";
    const auto profiles = base / "classic-system-defaults";
    launch.game_key = Key({System::gb, "fixture", "first.gb"});
    launch.core_id = "mgba";
    launch.save_profile_key = "profile-one";
    launch.settings_directory = (profiles / "one/config").string();
    launch.save_directory = (profiles / "one/saves").string();
    launch.options["test_video"] = "on";
    auto second = launch;
    second.game_key = Key({System::gb, "fixture", "second.gb"});

    Session session(host);
    assert(session.InspectOptions(api, launch) && session.HasSystemDefaults());
    assert(!fs::exists(launch.settings_directory) && !fs::exists(launch.save_directory));
    assert(Option(session, scaling).next_launch == "fit" && Option(session, scaling).inherits_system_default);
    assert(Option(session, "test_video", OptionScope::system).next_launch == "on");
    assert(session.SaveOption(scaling, "integer", OptionScope::system));
    assert(session.SaveOption("test_mode", "fast", OptionScope::system));
    assert(session.SaveOption("test_video", "off", OptionScope::system));
    const auto system_path = fs::path(launch.settings_directory) / "mgba-gb-defaults.json";
    const auto saved_system = Read(system_path);
    const auto manifest = nlohmann::json::parse(saved_system);
    assert(manifest.at("schema") == "nightshade-system-options/1" && manifest.at("profile") == "profile-one");
    assert(manifest.at("core") == "mgba" && manifest.at("system") == "gb");
    assert(!fs::exists(session.OptionsFile()) && !fs::exists(launch.save_directory));
    assert(!session.IntegerScaling() && Option(session, scaling).next_launch == "integer");

    assert(session.Open(api, second) && value_on_load == "fast" && Current("test_video") == "off" && session.IntegerScaling());
    assert(Option(session, "test_mode").inherits_system_default);
    assert(session.SaveOption(scaling, "fit") && session.SaveOption("test_mode", "accurate"));
    assert(session.IntegerScaling() && Current() == "fast" && !Option(session, scaling).inherits_system_default);
    const auto game_path = session.OptionsFile();
    const auto saved_game = Read(game_path);
    assert(Read(system_path) == saved_system);
    assert(session.Close() && session.Open(api, second));
    assert(!session.IntegerScaling() && value_on_load == "accurate" && !Option(session, "test_mode").inherits_system_default);
    assert(session.Close() && session.Open(api, launch));
    assert(session.IntegerScaling() && value_on_load == "fast" && session.Close());

    auto another_system = launch;
    another_system.game_key = Key({System::gbc, "fixture", "third.gbc"});
    assert(session.InspectOptions(api, another_system) && Option(session, scaling).next_launch == "fit");
    auto another_profile = launch;
    another_profile.save_profile_key = "profile-two";
    another_profile.settings_directory = (profiles / "two/config").string();
    assert(session.InspectOptions(api, another_profile) && Option(session, scaling).next_launch == "fit");
    fs::create_directories(another_profile.settings_directory);
    const auto copied = fs::path(another_profile.settings_directory) / system_path.filename();
    Write(copied, saved_system);
    assert(session.InspectOptions(api, another_profile) && !session.SystemOptionsWarning().empty());
    assert(!session.ResetOptions(OptionScope::system) && Read(copied) == saved_system);

    assert(session.InspectOptions(api, launch) && session.ResetOptions(OptionScope::system));
    assert(Option(session, scaling, OptionScope::system).next_launch == "fit");
    assert(Option(session, "test_video", OptionScope::system).next_launch == "on");
    assert(Read(game_path) == saved_game);
    assert(session.InspectOptions(api, second) && !Option(session, "test_mode").inherits_system_default);
    assert(session.SaveOption(scaling, "integer", OptionScope::system));
    assert(session.SaveOption("test_mode", "fast", OptionScope::system));
    auto mapping = Eden::kDefaultMapping;
    std::swap(mapping[0], mapping[1]);
    assert(session.SavePlayerOneMapping(mapping) && session.ResetOptions());
    assert(session.PlayerOneMapping() == mapping && Option(session, scaling).inherits_system_default);
    assert(Option(session, scaling).next_launch == "integer" && Option(session, "test_mode").next_launch == "fast");

    Session stale(host);
    assert(stale.InspectOptions(api, launch));
    assert(session.SaveOption("test_video", "off", OptionScope::system));
    const auto latest = Read(system_path);
    assert(!stale.ResetOptions(OptionScope::system) && Read(system_path) == latest);
    const auto pending = system_path.string() + ".pending";
    Write(pending, "interrupted write");
    assert(!session.ResetOptions(OptionScope::system));
    assert(Read(system_path) == latest && Read(pending) == "interrupted write");
    fs::remove(pending);

    const auto alias = profiles / "linked";
    fs::create_directory_symlink(profiles / "one", alias);
    auto redirected = another_profile;
    redirected.settings_directory = (alias / "config").string();
    assert(session.InspectOptions(api, redirected) && !session.SystemOptionsWarning().empty());
    assert(!session.SaveOption(scaling, "integer", OptionScope::system) && Read(system_path) == latest);

    Write(system_path, "malformed settings");
    assert(session.InspectOptions(api, second) && !session.SystemOptionsWarning().empty());
    assert(Option(session, scaling).next_launch == "fit" && session.PlayerOneMapping() == mapping);
    assert(!session.ResetOptions(OptionScope::system) && Read(system_path) == "malformed settings");
    assert(session.SaveOption(scaling, "integer") && Option(session, scaling).next_launch == "integer");
    assert(Read(system_path) == "malformed settings");
}
void CheckPlaybackSettings(const fs::path& base, const Api& api, TestHost& host, Launch launch) {
    using Nightshade::Systems::Key;
    using Nightshade::Systems::System;
    constexpr char playback[] = "nightshade_time_controls";
    launch.game_key = Key({System::nes, "fixture", "first.nes"});
    launch.core_id = "fceumm";
    launch.save_profile_key = "player-one";
    launch.settings_directory = (base / "playback/player-one/config").string();
    launch.save_directory = (base / "playback/player-one/saves").string();

    Session session(host);
    assert(session.InspectOptions(api, launch) && session.HasSystemDefaults());
    assert(Option(session, playback).next_launch == "off" && Option(session, playback).inherits_system_default);
    assert(!fs::exists(launch.settings_directory) && !fs::exists(launch.save_directory));
    assert(!session.SaveOption(playback, "invalid") && session.SaveOption(playback, "on", OptionScope::system));

    auto other_game = launch;
    other_game.game_key = Key({System::nes, "fixture", "second.nes"});
    assert(session.Open(api, other_game) && session.TimeControlsEnabled());
    assert(Option(session, playback).selected == "on" && Option(session, playback).inherits_system_default);
    assert(session.SaveOption(playback, "off") && session.TimeControlsEnabled());
    assert(Option(session, playback).next_launch == "off" && !Option(session, playback).inherits_system_default);
    assert(session.Close() && session.Open(api, other_game) && !session.TimeControlsEnabled());
    assert(session.ResetOptions() && Option(session, playback).next_launch == "on");
    assert(session.Close() && session.Open(api, other_game) && session.TimeControlsEnabled() && session.Close());
    assert(session.InspectOptions(api, launch) && Option(session, playback).next_launch == "on");

    auto other_profile = launch;
    other_profile.save_profile_key = "player-two";
    other_profile.settings_directory = (base / "playback/player-two/config").string();
    assert(session.InspectOptions(api, other_profile) && Option(session, playback).next_launch == "off");

    auto fds = launch;
    fds.game_key = Key({System::fds, "fixture", "disk.fds"});
    assert(session.InspectOptions(api, fds) && !session.TimeControlsEnabled());
    assert(Option(session, playback).next_launch == "off" && Option(session, playback).inherits_system_default);

    auto sgb = launch;
    sgb.core_id = "mgba";
    sgb.game_key = Key({System::sgb, "fixture", "sgb.gb"});
    assert(session.InspectOptions(api, sgb) && !session.TimeControlsEnabled());
    const auto sgb_options = session.Options();
    assert(std::none_of(sgb_options.begin(), sgb_options.end(), [&](const auto& option) { return option.key == playback; }));
    assert(!session.SaveOption(playback, "on"));
}
}
int main(int argc, char** argv) {
    assert(argc == 2);
    const fs::path base = argv[1]; fs::create_directories(base);
    Write(base / "original.rom", "Original diagnostic fixture");
    Launch launch{(base / "original.rom").string(), "nightshade-system:gb:disk:original.rom", "testcore", "test-v1",
        (base / "bios").string(), (base / "saves").string(), {}, (base / "player-one/config").string()};
    TestHost host;
    const auto api = FakeCore();
    std::string config;
    for (registration = 0; registration != 5; ++registration) {
        Session session(host); assert(session.Open(api, launch));
        config = session.OptionsFile();
        assert(value_on_load == "accurate" && !Changed());
        const auto cpu = Option(session, "test_mode");
        const auto video = Option(session, "test_video");
        assert(cpu.label == "CPU mode" && video.label == "Video filter");
        assert(cpu.default_value == "accurate" && cpu.selected == "accurate" && cpu.next_launch == "accurate");
        if (registration) assert(cpu.description == "Choose the emulated CPU mode." && cpu.values.front().label == "Fast");
        if (registration >= 3) assert(cpu.category == "Processor" && video.category == "Picture");
        assert(!session.SaveOption("missing", "fast") && !session.SaveOption("test_mode", "invalid"));
        assert(session.SaveOption("test_mode", "fast"));
        assert(Current() == "accurate" && !Changed() && Option(session, "test_mode").next_launch == "fast");
        assert(session.Close() && session.Open(api, launch) && value_on_load == "fast");
        assert(Option(session, "test_mode").next_launch == "fast");
        const auto good = Read(config);
        Write(config + ".pending", "owned by an interrupted save");
        assert(!session.SaveOption("test_mode", "accurate") && Read(config) == good);
        assert(Option(session, "test_mode").next_launch == "fast" && Read(config + ".pending") == "owned by an interrupted save");
        fs::remove(config + ".pending");
        assert(session.ResetOptions() && Current() == "fast" && Option(session, "test_mode").next_launch == "accurate");
        assert(session.Close());
    }
    registration = 4;
    {
        Session session(host); assert(session.Open(api, launch));
        assert(environment(RETRO_ENVIRONMENT_SET_VARIABLE, nullptr));
        retro_variable forced{"test_mode", "fast"}; assert(environment(RETRO_ENVIRONMENT_SET_VARIABLE, &forced));
        assert(Changed() && !Changed() && Current() == "fast" && display_updates);
        assert(!Option(session, "test_video").visible);
        Register(); assert(Current() == "fast");
        assert(session.SaveOption("test_mode", "fast"));
        assert(session.Close());
    }
    // A physical move with the same stable game identity keeps settings; another player,
    // game or core cannot inherit them, even if handed a copied config document.
    const auto saved = Read(config);
    const auto document = nlohmann::json::parse(saved);
    fs::rename(base / "original.rom", base / "moved.rom"); launch.game_path = (base / "moved.rom").string();
    for (unsigned scenario = 0; scenario < 4; ++scenario) {
        auto isolated = launch;
        if (scenario == 1) isolated.game_key += "-other";
        if (scenario == 2) isolated.settings_directory = (base / "player-two/config").string();
        if (scenario == 3) isolated.core_id = "othercore";
        Session session(host); assert(session.Open(api, isolated));
        assert(value_on_load == (scenario ? "accurate" : "fast"));
        const auto other_file = session.OptionsFile(); assert(session.Close());
        if (scenario == 1 || scenario == 3) {
            Write(other_file, saved); assert(session.Open(api, isolated));
            assert(value_on_load == "accurate" && !session.OptionsWarning().empty());
            assert(!session.ResetOptions() && Read(other_file) == saved); assert(session.Close());
        }
    }
    // Reset respects Nightshade's system defaults rather than the core's first value.
    {
        auto overridden = launch; overridden.options["test_mode"] = "fast";
        Session session(host); assert(session.Open(api, overridden));
        assert(session.ResetOptions() && Option(session, "test_mode").next_launch == "fast");
        assert(session.SaveOption("test_mode", "accurate"));
        assert(session.Close() && session.Open(api, overridden) && value_on_load == "accurate");
        assert(session.ResetOptions() && session.Close());
        assert(session.Open(api, overridden) && value_on_load == "fast"); assert(session.Close());
    }
    // Reject unreadable or malformed settings as a whole and never overwrite evidence.
    auto wrong_value = document; wrong_value["values"]["test_mode"] = 7;
    auto wrong_schema = document; wrong_schema["schema"] = 7;
    auto too_many = document; for (unsigned i = 0; i < 257; ++i) too_many["values"]["extra" + std::to_string(i)] = "off";
    for (const auto& text : {std::string{}, std::string{"{"}, std::string(65537, ' '), std::string{"[]"}, wrong_value.dump(), wrong_schema.dump(), too_many.dump()}) {
        Write(config, text); Session session(host); assert(session.Open(api, launch));
        assert(value_on_load == "accurate" && !session.OptionsWarning().empty());
        assert(session.Run() && !session.SaveOption("test_mode", "fast") && !session.ResetOptions());
        assert(session.Close() && Read(config) == text);
    }
    fs::remove(config); fs::create_symlink(base / "moved.rom", config);
    {
        Session session(host); assert(session.Open(api, launch));
        assert(!session.OptionsWarning().empty() && !session.ResetOptions());
        assert(session.Close() && Read(base / "moved.rom") == "Original diagnostic fixture");
    }
    fs::remove(config);
    // Unsupported values from an older core revert to defaults, without rewriting the file.
    auto unsupported = document; unsupported["values"]["test_mode"] = "retired"; Write(config, unsupported.dump());
    {
        Session session(host); assert(session.Open(api, launch));
        assert(value_on_load == "accurate" && session.OptionsWarning().empty());
        assert(session.Close() && Read(config) == unsupported.dump());
    }
    // A failed load retains descriptors for the recovery menu, while releasing the core.
    reject_load = true;
    {
        Session session(host); assert(!session.Open(api, launch));
        assert(Option(session, "test_mode").label == "CPU mode" && Option(session, "test_video").visible);
        assert(session.SaveOption("test_mode", "fast"));
        reject_load = false; assert(session.Open(api, launch) && value_on_load == "fast");
        assert(session.Close());
    }
    assert(host.warnings >= 10);
    std::cout << "PASS: legacy/v1/v2/intl metadata, next-launch persistence, per-player/game/core isolation, stable moves, atomic retry, defaults, malformed/symlink preservation and failed-load recovery\n";

    {
        auto no_options = api;
        no_options.set_environment = [](retro_environment_t callback) { environment = callback; };
        no_options.init = [] {};
        no_options.load_game = [](const retro_game_info*) { return true; };
        auto picture = launch;
        picture.settings_directory = (base / "picture/config").string();
        constexpr char scaling[] = "nightshade_picture_scale";
        constexpr char filter[] = "nightshade_screen_filter";
        Session session(host);
        assert(session.InspectOptions(no_options, picture));
        assert(Option(session, scaling).next_launch == "fit" && Option(session, filter).next_launch == "off");
        const auto picture_file = session.OptionsFile();
        fs::create_directories(picture.settings_directory);
        Write(picture_file, document.dump()); // legacy file with only core settings
        assert(session.InspectOptions(no_options, picture));
        assert(!session.IntegerScaling() && Option(session, scaling).next_launch == "fit");
        assert(session.PictureFilter() == ScreenFilter::off && Option(session, filter).next_launch == "off");
        assert(!session.SaveOption(scaling, "stretch") && session.SaveOption(scaling, "integer"));
        assert(!session.SaveOption(filter, "invalid") && session.SaveOption(filter, "crt"));
        const auto updated = nlohmann::json::parse(Read(picture_file));
        assert(updated.at("schema") == document.at("schema"));
        const auto& values = updated.at("values");
        assert(values.at("test_mode") == "fast" && values.at(scaling) == "integer" && values.at(filter) == "crt");
        assert(!session.IntegerScaling() && Option(session, scaling).next_launch == "integer");
        assert(session.PictureFilter() == ScreenFilter::off && Option(session, filter).next_launch == "crt");
        assert(session.Open(no_options, picture) && session.IntegerScaling());
        assert(session.PictureFilter() == ScreenFilter::crt);
        retro_variable core_spoof[]{{scaling, "Spoof; stretched"}, {filter, "Spoof; off|lcd"}, {}};
        assert(environment(RETRO_ENVIRONMENT_SET_VARIABLES, core_spoof));
        for (const auto& [key, value] : {std::pair{scaling, "fit"}, std::pair{filter, "lcd"}}) {
            retro_variable query{key, nullptr};
            retro_variable write{key, value};
            assert(!environment(RETRO_ENVIRONMENT_GET_VARIABLE, &query) && !query.value);
            assert(!environment(RETRO_ENVIRONMENT_SET_VARIABLE, &write));
        }
        assert(Option(session, scaling).selected == "integer" && Option(session, filter).selected == "crt");
        auto other_profile = picture;
        other_profile.settings_directory = (base / "other-picture/config").string();
        assert(session.Close() && session.Open(no_options, other_profile) && !session.IntegerScaling());
        assert(session.PictureFilter() == ScreenFilter::off);
        assert(session.Close() && session.Open(no_options, picture) && session.IntegerScaling());
        assert(session.ResetOptions() && session.IntegerScaling() && Option(session, scaling).next_launch == "fit");
        assert(session.PictureFilter() == ScreenFilter::crt && Option(session, filter).next_launch == "off");
        assert(session.Close() && session.Open(no_options, picture) && !session.IntegerScaling());
        assert(session.PictureFilter() == ScreenFilter::off && session.Close());
    }
    std::cout << "PASS: game picture settings with no core options, legacy JSON migration, core isolation, next-launch application, profile scope and reset\n";

    {
        auto controls = launch;
        controls.settings_directory = (base / "controls/config").string();
        Session session(host);
        assert(session.InspectOptions(api, controls) && !session.PlayerOneMapping());
        const auto file = session.OptionsFile();
        fs::create_directories(controls.settings_directory);
        Write(file, document.dump());
        assert(session.Open(api, controls) && value_on_load == "fast" && !session.PlayerOneMapping());
        const auto remapped = Eden::Assign(Eden::kDefaultMapping, Eden::game_a, Eden::pad_cross);
        assert(remapped[Eden::game_b] == Eden::pad_circle && session.SavePlayerOneMapping(remapped));
        assert(nlohmann::json::parse(Read(file)).at("values").at("test_mode") == "fast");
        assert(session.SaveOption("test_video", "on") && session.PlayerOneMapping() == remapped);
        assert(session.ResetOptions() && session.PlayerOneMapping() == remapped);
        const auto durable = Read(file);
        Write(file + ".pending", "interrupted controls write");
        assert(!session.SavePlayerOneMapping(std::nullopt) && session.PlayerOneMapping() == remapped);
        assert(Read(file) == durable && Read(file + ".pending") == "interrupted controls write");
        fs::remove(file + ".pending");
        auto invalid = remapped;
        invalid[Eden::game_b] = Eden::pad_cross;
        assert(!session.SavePlayerOneMapping(invalid) && Read(file) == durable);
        assert(session.Close() && session.Open(api, controls) && session.PlayerOneMapping() == remapped);

        auto other_profile = controls;
        other_profile.settings_directory = (base / "other-controls/config").string();
        assert(session.Close() && session.Open(api, other_profile) && !session.PlayerOneMapping());
        auto other_game = controls;
        other_game.game_key += "-other";
        assert(session.Close() && session.Open(api, other_game) && !session.PlayerOneMapping());
        assert(session.Close() && session.Open(api, controls) && session.PlayerOneMapping() == remapped);
        assert(session.SavePlayerOneMapping(std::nullopt) && !session.PlayerOneMapping());
        assert(!nlohmann::json::parse(Read(file)).contains("player_one_mapping"));
        auto broken = nlohmann::json::parse(durable);
        broken["player_one_mapping"] = {{"a", "cross"}}; // duplicates B in the default map
        broken["values"] = {{"test_mode", "fast"}, {"nightshade_picture_scale", "integer"}};
        Write(file, broken.dump());
        assert(session.Close() && session.Open(api, controls) && !session.PlayerOneMapping());
        assert(value_on_load == "fast" && session.IntegerScaling() && session.OptionsWarning().empty());
        assert(!session.PlayerOneMappingWarning().empty() && !session.SaveOption("test_mode", "accurate"));
        assert(session.Error().find("Button mapping") != std::string::npos && !session.ResetOptions());
        assert(Read(file) == broken.dump());
        assert(session.SavePlayerOneMapping(remapped) && session.PlayerOneMappingWarning().empty());
        const auto repaired = nlohmann::json::parse(Read(file));
        assert(repaired.at("values") == broken.at("values"));
        assert((repaired.at("player_one_mapping") == nlohmann::json{{"a", "cross"}, {"b", "circle"}}));
        assert(session.Close());

        Write(file, broken.dump());
        assert(session.Open(api, controls) && !session.PlayerOneMappingWarning().empty());
        assert(session.SavePlayerOneMapping(std::nullopt) && session.PlayerOneMappingWarning().empty());
        const auto reset = nlohmann::json::parse(Read(file));
        assert(!reset.contains("player_one_mapping") && reset.at("values") == broken.at("values"));
        assert(session.SaveOption("test_mode", "accurate") && session.Close());
    }
    std::cout << "PASS: classic player-one mapping migration, profile and game isolation, atomic failure and reset\n";
    CheckSystemDefaults(base, api, host, launch);
    std::cout << "PASS: per-system core and picture defaults, factory/game reset, read-only inspection, profile and system isolation, stale writes and symlink refusal\n";
    CheckPlaybackSettings(base, api, host, launch);
    std::cout << "PASS: opt-in NES playback settings, FDS default isolation, next-launch override and reset, profile isolation and unsupported SGB\n";

    {
        auto ds_api = api;
        ds_api.set_environment = [](retro_environment_t) { assert(false); };
        ds_api.init = [] { assert(false); };
        auto ds = launch;
        ds.core_id = "melondsds";
        ds.game_key = "nightshade-system:ds:fixture:first.nds";
        ds.game_path = (base / "ds-audio/no-game.nds").string();
        ds.save_profile_key = "player-one";
        ds.save_directory = (base / "ds-audio/saves").string();
        ds.system_directory = (base / "ds-audio/bios").string();
        ds.settings_directory = (base / "ds-audio/config").string();
        constexpr char sound[] = "melonds_audio_interpolation";
        Session session(host);
        const auto chosen = [&] {
            const auto options = session.Options();
            const auto option = std::find_if(options.begin(), options.end(), [&](const auto& value) { return value.key == sound; });
            assert(option != options.end() && option->values.size() == 5);
            return option->next_launch;
        };
        assert(session.InspectOptions(ds_api, ds) && chosen() == "disabled");
        assert(!fs::exists(base / "ds-audio"));
        assert(session.SaveOption(sound, "cubic", OptionScope::system));
        assert(chosen() == "cubic");
        assert(session.SaveOption(sound, "gaussian") && chosen() == "gaussian");
        ds.game_key = "nightshade-system:ds:fixture:second.nds";
        assert(session.InspectOptions(ds_api, ds) && chosen() == "cubic");
        assert(!fs::exists(ds.save_directory) && !fs::exists(ds.system_directory));
        std::cout << "PASS: DS sound interpolation in cold game settings, with system defaults and per-game overrides\n";
    }

    struct PortsHost : TestHost {
        std::vector<unsigned> reads, rumbles;
        std::int16_t Input(unsigned port, unsigned, unsigned, unsigned) override {
            reads.push_back(port);
            return static_cast<std::int16_t>(10 + port);
        }
        bool Rumble(unsigned port, retro_rumble_effect, std::uint16_t) override {
            rumbles.push_back(port);
            return true;
        }
    } ports_host;
    static std::vector<unsigned> assigned;
    static retro_input_state_t input;
    auto ports_api = api;
    ports_api.set_controller_port_device = [](unsigned port, unsigned device) {
        assert(device == RETRO_DEVICE_JOYPAD);
        assigned.push_back(port);
    };
    ports_api.set_input_state = [](retro_input_state_t callback) { input = callback; };
    launch.settings_directory.clear();
    for (const auto& [core, expected] : std::array{
             std::pair{"testcore", std::vector<unsigned>{0}},
             std::pair{"mesen", std::vector<unsigned>{0, 1}},
             std::pair{"fceumm", std::vector<unsigned>{0, 1, 2, 3}}}) {
        launch.core_id = core;
        assigned.clear(); ports_host.reads.clear(); ports_host.rumbles.clear();
        Session session(ports_host);
        assert(session.Open(ports_api, launch) && assigned == expected);
        retro_rumble_interface rumble{};
        assert(environment(RETRO_ENVIRONMENT_GET_RUMBLE_INTERFACE, &rumble));
        for (unsigned port = 0; port <= kMaxJoypadPorts; ++port) {
            const bool assigned_port = port < expected.size();
            const auto value = static_cast<std::int16_t>(assigned_port ? 10 + port : 0);
            assert(input(port, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_MASK) == value);
            assert(rumble.set_rumble_state(port, RETRO_RUMBLE_STRONG, 65535) == assigned_port);
        }
        assert(ports_host.reads == expected && ports_host.rumbles == expected);
        assert(session.Close());
    }
    std::cout << "PASS: controller registration and callbacks stay within each core's supported ports\n";
}
