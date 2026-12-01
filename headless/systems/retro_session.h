// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "../button_mapping.h"
#include "../compatibility_report.h"
#include "achievement_session.h"
#include "battery_snapshot.h"
#include "frame_resume.h"
#include "catalog.h"
#include "libretro/libretro.h"
#include "nes_hd_pack.h"
#include "retro_files.h"
#include <array>
#include <atomic>
#include <cstdint>
#include <deque>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace Nightshade::Retro {
inline constexpr unsigned kMaxJoypadPorts = 4;

// Standard pad ports used by the pinned cores. SNES multitaps and PS1 expansion
// modes require a separate device configuration.
inline constexpr unsigned JoypadPorts(std::string_view core, Systems::System system = Systems::System::switch1) {
    if (core == "fceumm" || core == "mupen64plus_next" || core == "mednafen_pce") return kMaxJoypadPorts;
    if (core == "bsnes" || core == "mesen" || core == "mesens" || core == "swanstation" || core == "gw" ||
        core == "blastem" || core == "geolith" || core == "mednafen_saturn" || core == "flycast") return 2;
    if (core == "gearsystem" && system == Systems::System::mastersystem) return 2;
    return 1;
}

// The same host drives statically linked PS5 cores and dynamically loaded host-test cores.
// Binding is explicit: never probe arbitrary .so files from a game's directory.
struct Api {
    decltype(&retro_api_version) api_version{};
    decltype(&retro_init) init{};
    decltype(&retro_deinit) deinit{};
    decltype(&retro_set_environment) set_environment{};
    decltype(&retro_set_video_refresh) set_video_refresh{};
    decltype(&retro_set_audio_sample) set_audio_sample{};
    decltype(&retro_set_audio_sample_batch) set_audio_sample_batch{};
    decltype(&retro_set_input_poll) set_input_poll{};
    decltype(&retro_set_input_state) set_input_state{};
    decltype(&retro_get_system_info) get_system_info{};
    decltype(&retro_get_system_av_info) get_system_av_info{};
    decltype(&retro_set_controller_port_device) set_controller_port_device{};
    decltype(&retro_load_game) load_game{};
    decltype(&retro_unload_game) unload_game{};
    decltype(&retro_run) run{};
    decltype(&retro_reset) reset{};
    decltype(&retro_serialize_size) serialize_size{};
    decltype(&retro_serialize) serialize{};
    decltype(&retro_unserialize) unserialize{};
    decltype(&retro_get_memory_data) get_memory_data{};
    decltype(&retro_get_memory_size) get_memory_size{};
    void (*save_files)(){}; // explicit pinned-core extension; never discovered from game media
    // Collect the final battery bytes without leaving the running game changed.
    bool (*exit_save_ram)(void*, std::size_t){};
    bool Complete() const;
};
struct Frame {
    const void* pixels = nullptr;
    unsigned width = 0, height = 0;
    std::size_t pitch = 0;
    retro_pixel_format format = RETRO_PIXEL_FORMAT_0RGB1555;
};
class Host {
public:
    virtual ~Host() = default;
    virtual void Video(const Frame&) = 0;
    virtual void Audio(std::span<const std::int16_t> interleaved, double sample_rate) = 0;
    virtual void PollInput() = 0;
    virtual std::int16_t Input(unsigned port, unsigned device, unsigned index, unsigned id) = 0;
    virtual bool Rumble(unsigned, retro_rumble_effect, std::uint16_t) { return false; }
    virtual void Message(const std::string&) {}
    virtual void Notification(const std::string& text) { Message(text); }
    // Hardware rendering is opt-in. Open leaves the core context current; Enter/
    // Leave bracket core calls, preserving the frontend's independent GL state.
    virtual bool SupportsHardware(const retro_hw_render_callback&) { return false; }
    virtual bool OpenHardware(const retro_hw_render_callback&, const retro_game_geometry&) { return false; }
    virtual bool EnterHardware() { return false; }
    virtual bool LeaveHardware() { return false; }
    virtual void CloseHardware() {}
    virtual std::uintptr_t HardwareFramebuffer() { return 0; }
    virtual retro_proc_address_t HardwareProcAddress(const char*) { return nullptr; }
    virtual void HardwareVideo(unsigned, unsigned, bool) {}
};
struct Launch {
    std::string game_path;
    std::string game_key;
    std::string core_id;
    std::string core_revision; // state compatibility includes the exact source/build revision
    std::string system_directory;
    std::string save_directory; // already isolated by system and player profile
    std::map<std::string, std::string> options;
    std::string settings_directory{}; // separate per-system/player configuration, not game media
    std::string save_profile_key{}; // persisted player identity required for snapshot capture
    bool compatibility_report = false;
    std::optional<Systems::Root> homebrew3ds_root{}; // confirmed library root for the experimental 3DSX core
};
// The caller owns the evaluator until the game has closed. The set revision
// identifies the exact definitions and provider progress format for this game.
struct AchievementLaunch {
    Achievements::Evaluator& evaluator;
    unsigned console;
    Achievements::Mode mode;
    Achievements::Digest set_revision;
    std::optional<Achievements::Digest> expected_content{};
};
struct AchievementCartridge {
    unsigned console{};
    std::string service_hash;
    Achievements::Digest content{};
};
unsigned AchievementConsole(Systems::System system);
std::string SaveBaseFor(const std::string& directory, std::string_view game_key);
struct CoreOptionValue { std::string value, label; };
struct CoreOption {
    std::string key, label, description, category, default_value, selected, next_launch;
    std::vector<CoreOptionValue> values;
    bool visible = true;
    bool inherits_system_default = false;
};
enum class OptionScope { game, system };
enum class SaveReadiness { unavailable, current, pending, failed };
enum class ScreenFilter { off, crt, lcd };
enum class Playback { normal, fast_forward, slow_motion, rewind };
inline constexpr unsigned kRewindFrameInterval = 4;
class Session {
public:
    explicit Session(Host& host) : host_(host) {}
    ~Session();
    Session(const Session&) = delete;
    Session& operator=(const Session&) = delete;
    bool Open(const Api& api, const Launch& launch, const AchievementLaunch* achievements = nullptr);
    // Only a deliberate Continue action may open from an automatic checkpoint.
    // Failure closes without saving or running new frames; the caller can offer Play.
    bool OpenForContinue(const Api& api, const Launch& launch, const AchievementLaunch* achievements = nullptr);
    // Read core option metadata without loading media, running frames or opening saves.
    // The core is deinitialized before returning; SaveOption/ResetOptions remain usable.
    bool InspectOptions(const Api& api, const Launch& launch);
    // Resolve the launch fingerprint for an already-resolved game and persisted player.
    // Ordinary media hashing needs no core. Only audited firmware-selecting cores are
    // loaded temporarily, without live saves, restore replay, or frontend output.
    std::optional<BatterySnapshot::Identity> InspectSnapshotIdentity(const Api& api, const Launch& launch);
    std::optional<AchievementCartridge> InspectAchievementCartridge(const Api& api, const Launch& launch);
    // Run one forward frame. The presenter controls wall-clock pacing.
    bool Run(Playback playback = Playback::normal);
    bool TimeControlsEnabled() const { return time_controls_; }
    bool AllowsPlayback(Playback playback) const;
    // Restore and present an earlier in-memory checkpoint without running a frame.
    // A false result can also mean the player has reached the end of history.
    bool RewindFrame();
    void IdleAchievements();
    bool Close(); // reports a save failure, even though the core is always unloaded
    bool SaveRam();
    bool SaveRamForExit(); // A failed save leaves the live session available for retry.
    // Optional save point after a successful intentional SaveRamForExit, before Close.
    FrameResume::SaveResult SaveFrameResume();
    SaveReadiness SaveStatus() const;
    bool SaveState(unsigned slot);
    bool LoadState(unsigned slot);
    bool AllowsSaveStates() const;
    bool CanUndoLoadState() const { return loaded_ && !shutdown_ && AllowsSaveStates() && undo_load_state_.has_value(); }
    bool UndoLoadState();
    bool SetOption(const std::string& key, const std::string& value);
    std::vector<CoreOption> Options(OptionScope scope = OptionScope::game) const;
    bool SaveOption(const std::string& key, const std::string& value, OptionScope scope = OptionScope::game);
    bool ResetOptions(OptionScope scope = OptionScope::game);
    bool HasSystemDefaults() const { return !system_options_name_.empty(); }
    const std::string& SystemOptionsWarning() const { return system_options_warning_; }
    const std::optional<Eden::ButtonMapping>& PlayerOneMapping() const { return player_one_mapping_; }
    const std::string& PlayerOneMappingWarning() const { return player_one_mapping_warning_; }
    bool SavePlayerOneMapping(std::optional<Eden::ButtonMapping> mapping);
    bool IntegerScaling() const { return integer_scaling_; }
    ScreenFilter PictureFilter() const { return screen_filter_; }
    const std::string& OptionsFile() const { return options_file_; }
    const std::string& OptionsWarning() const { return options_warning_; }
    const std::string& Error() const { return error_; }
    const retro_system_av_info& AV() const { return av_; }
    bool ShutdownRequested() const { return shutdown_; }
    const std::string& SaveBase() const { return save_base_; }
    std::optional<Compatibility::Content> ReportContent() const { return report_content_; }
private:
    enum class PrepareMode { play, continue_game, options, snapshot_identity };
    bool OpenGame(const Api& api, const Launch& launch, const AchievementLaunch* achievements, PrepareMode mode);
    bool Prepare(const Api& api, const Launch& launch, PrepareMode mode, const AchievementLaunch* achievements = nullptr,
                 AchievementCartridge* cartridge = nullptr);
    BatterySnapshot::Identity SnapshotIdentity() const;
    FrameResume::Identity FrameIdentity() const;
    bool OpenFrameResume(const BatterySnapshot::Members& loaded);
    bool RegisterOptions(std::vector<CoreOption> options);
    std::string FactoryOption(const CoreOption& option) const;
    std::string SystemOption(const CoreOption& option) const;
    CoreOption ConfiguredOption(CoreOption option, OptionScope scope) const;
    void LoadOptions();
    void LoadSystemOptions();
    std::optional<std::map<std::string, std::string>> ReadSystemOptions(int directory) const;
    bool WriteSystemOptions(const std::map<std::string, std::string>& values);
    bool WriteOptions(const std::map<std::string, std::string>& values, std::optional<Eden::ButtonMapping> mapping);
    static bool Environment(unsigned command, void* data);
    static void Video(const void*, unsigned, unsigned, std::size_t);
    static std::uintptr_t HardwareFramebuffer();
    static retro_proc_address_t HardwareProcAddress(const char*);
    static void AudioSample(std::int16_t, std::int16_t);
    static std::size_t AudioBatch(const std::int16_t*, std::size_t);
    static void PollInput();
    static std::int16_t Input(unsigned, unsigned, unsigned, unsigned);
    static bool Rumble(unsigned, retro_rumble_effect, std::uint16_t);
    static void Log(retro_log_level, const char*, ...);
    bool LoadRam(BatterySnapshot::Members& members);
    bool WriteRam(bool exiting);
    bool LoadFiles(BatterySnapshot::Member& member);
    bool SaveFileCollection(BatterySnapshot::Member* member);
    void CaptureBatterySnapshot(BatterySnapshot::Phase phase, const BatterySnapshot::Members& members);
    bool Serialize(void*, std::size_t);
    bool Unserialize(const void*, std::size_t);
    struct SavedState {
        std::vector<std::uint8_t> core, progress;
    };
    struct RewindPoint {
        std::uint64_t frame_number = 0;
        SavedState state;
        Frame image;
        std::vector<std::uint8_t> pixels;
        std::size_t Bytes() const { return state.core.capacity() + state.progress.capacity() + pixels.capacity(); }
    };
    bool RestoreState(std::span<const std::uint8_t> state, std::span<const std::uint8_t> progress, SavedState& previous);
    void CaptureRewindPoint();
    void ClearRewindHistory();
    void DropNewestRewindPoint();
    bool Fail(const std::string& message);
    bool ValidAV(const retro_system_av_info&) const;
    Host& host_;
    Api api_;
    Launch launch_;
    retro_system_av_info av_{};
    retro_hw_render_callback hardware_{};
    bool hardware_requested_ = false, hardware_open_ = false;
    retro_pixel_format pixel_format_ = RETRO_PIXEL_FORMAT_0RGB1555;
    struct ArchivedContent {
        std::string member, virtual_path, directory, stem, extension;
        retro_game_info_ext info{};
        bool memory_override = false;
    };
    std::optional<ArchivedContent> archived_;
    NesHdPack::Reader nes_hd_pack_;
    std::vector<std::uint8_t> rom_;
    std::optional<SavedState> undo_load_state_;
    std::deque<RewindPoint> rewind_history_;
    std::optional<RewindPoint> rewind_capture_;
    std::size_t rewind_bytes_ = 0;
    std::uint64_t frame_number_ = 0;
    Playback playback_ = Playback::normal;
    bool time_controls_supported_ = false, time_controls_ = false, rewind_failed_ = false;
#if NIGHTSHADE_ENABLE_ACHIEVEMENTS
    std::unique_ptr<Achievements::Session> achievements_;
#endif
    std::array<std::uint8_t, 32> game_digest_{}, core_digest_{};
    std::optional<Compatibility::Content> report_content_;
    std::optional<BatterySnapshot::Members> exit_battery_;
    std::map<std::string, CoreOption> options_;
    std::vector<std::string> option_order_;
    std::map<std::string, std::string> saved_options_, system_options_;
    std::optional<Eden::ButtonMapping> player_one_mapping_;
    std::string player_one_mapping_warning_;
    std::string options_file_, options_warning_;
    std::string system_options_name_, system_options_id_, system_options_warning_;
    bool integer_scaling_ = false;
    ScreenFilter screen_filter_ = ScreenFilter::off;
    bool (*update_option_display_)() = nullptr;
    bool updating_option_display_ = false;
    std::string save_base_, error_, core_error_;
    std::string homebrew_work_directory_;
    std::string save_files_directory_;
    SaveFiles save_files_;
    SaveReadiness save_readiness_ = SaveReadiness::current;
    unsigned joypad_ports_ = 1;
    std::size_t loaded_battery_bytes_ = 0;
    bool has_run_ = false;
    bool battery_saved_for_exit_ = false;
    bool inspecting_identity_ = false;
    bool initialized_ = false, loaded_ = false, save_allowed_ = false, shutdown_ = false, variables_changed_ = false;
    static std::atomic<Session*> active_;
};
} // namespace Nightshade::Retro
