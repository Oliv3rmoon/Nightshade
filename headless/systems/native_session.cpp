// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#include "native_session.h"
#include "battery_restore.h"
#include "classic_mapping_view.h"
#if NIGHTSHADE_ENABLE_ACHIEVEMENTS
#include "achievement_http.h"
#include "../system_keyboard.h"
#endif
#include "library_roots.h"
#include "presentation.h"
#include "core_activity.h"
#include "hardware_gl.h"
#include "pause_menu_access.h"
#include "pause_menu_style.h"
#include "assets_dir.h"
#include "profiles.h"
#include "recent_frames.h"
#include "audio_out_init.h"
#include "pe/audio/mixer.hpp"
#include "pe/core/file.hpp"
#include "pe/gfx/gl_batch.hpp"
#include "pe/gfx/image.hpp"
#include "pe/platform/audio_out.hpp"
#include "pe/platform/display_egl.hpp"
#include <algorithm>
#include <chrono>
#include <filesystem>
#include <functional>
#include <string_view>
#include <thread>
#include <utility>

namespace {
struct LoginUserIdList {
    std::int32_t ids[4]{-1, -1, -1, -1};
};
}
extern "C" std::int32_t sceUserServiceGetLoginUserIdList(LoginUserIdList* list);

namespace Nightshade::Systems {
namespace {
using Clock = std::chrono::steady_clock;
using namespace ps5::pad;

std::string SystemDirectory(System system) {
    return std::string(Eden::kDataDir) + "/systems/" + std::string(Describe(system).id);
}

std::string ProfileDirectory(System system, std::string_view profile_key) {
    return SystemDirectory(system) + "/profiles/" + std::string(profile_key);
}

using Retro::BatterySnapshot::RestorePoint;
struct SnapshotEntry {
    RestorePoint point;
    std::string_view label;
    const char* file;
};
constexpr std::array kSnapshotEntries{
    SnapshotEntry{RestorePoint::before, "Before last play", "before"},
    SnapshotEntry{RestorePoint::after, "After last save", "after"},
    SnapshotEntry{RestorePoint::recovery, "Before last restore", "recovery"},
};
struct SnapshotMenu {
    std::array<bool, kSnapshotEntries.size()> available{};
    unsigned selection = 0;
    std::optional<Retro::BatterySnapshot::SnapshotToken> confirmed_snapshot;
    std::string notice;
};
struct AchievementMenu {
    bool hardcore = false;
    bool connecting = false;
    std::string notice;
};

#if NIGHTSHADE_ENABLE_ACHIEVEMENTS
std::optional<std::string> ReadAchievementField(std::u16string title, bool password) {
    Eden::TextRequest request;
    request.title = std::move(title);
    request.max_length = 128;
    request.password = password;
    const std::atomic_bool stop{false};
    return Eden::AskSystemKeyboardUtf8(request, stop);
}
#endif

SnapshotMenu ReadSnapshotMenu(const std::string& save_base) {
    SnapshotMenu menu;
    const std::filesystem::path directory(save_base + ".snapshots");
    std::error_code error;
    if (!save_base.empty() && std::filesystem::is_directory(std::filesystem::symlink_status(directory, error)) && !error) {
        for (unsigned row = 0; row < kSnapshotEntries.size(); ++row) {
            menu.available[row] = std::filesystem::is_regular_file(
                std::filesystem::symlink_status(directory / kSnapshotEntries[row].file, error));
        }
    }
    const auto first = std::find(menu.available.begin(), menu.available.end(), true);
    if (first == menu.available.end()) menu.notice = "Play this game to create save snapshots.";
    else menu.selection = static_cast<unsigned>(first - menu.available.begin());
    return menu;
}

std::string_view SnapshotRestoreMessage(Retro::BatterySnapshot::RestoreResult result) {
    using Retro::BatterySnapshot::RestoreResult;
    switch (result) {
    case RestoreResult::restored: return "Snapshot restored. Nightshade kept a recovery copy.";
    case RestoreResult::invalid_snapshot: return "This snapshot could not be verified for this game and player.";
    case RestoreResult::snapshot_changed: return "The selected snapshot changed. Select it again to review the current copy.";
    case RestoreResult::live_conflict: return "The current save changed. The restore stopped.";
    case RestoreResult::journal_pending: return "The restore is incomplete. Nightshade checks it before the next launch.";
    default: return "The snapshot could not be restored. Check the save folder and try again.";
    }
}

void ApplyMgbaDefaults(System system, Retro::Launch& launch) {
    switch (system) {
    case System::gb: launch.options["mgba_gb_model"] = "Game Boy"; break;
    case System::gbc: launch.options["mgba_gb_model"] = "Game Boy Color"; break;
    case System::sgb:
        launch.options["mgba_gb_model"] = "Super Game Boy";
        launch.options["mgba_sgb_borders"] = "ON";
        break;
    default: launch.options["mgba_gb_model"] = "Game Boy Advance"; break;
    }
}

#if defined(NIGHTSHADE_CORE_MUPEN64PLUS_NEXT_INTERPRETER_ONLY) && NIGHTSHADE_CORE_MUPEN64PLUS_NEXT_INTERPRETER_ONLY
constexpr char kN64CpuOption[] = "mupen64plus-cpucore";
constexpr char kN64CachedInterpreter[] = "cached_interpreter";
constexpr char kN64PureInterpreter[] = "pure_interpreter";
#endif

#ifdef NIGHTSHADE_CORE_MUPEN64PLUS_NEXT
extern "C" {
#define CORE_DECL(name) decltype(retro_##name) mupen64plus_next_retro_##name
CORE_DECL(api_version); CORE_DECL(init); CORE_DECL(deinit); CORE_DECL(set_environment);
CORE_DECL(set_video_refresh); CORE_DECL(set_audio_sample); CORE_DECL(set_audio_sample_batch);
CORE_DECL(set_input_poll); CORE_DECL(set_input_state); CORE_DECL(get_system_info);
CORE_DECL(get_system_av_info); CORE_DECL(set_controller_port_device); CORE_DECL(load_game);
CORE_DECL(unload_game); CORE_DECL(run); CORE_DECL(reset); CORE_DECL(serialize_size);
CORE_DECL(serialize); CORE_DECL(unserialize); CORE_DECL(get_memory_data); CORE_DECL(get_memory_size);
#undef CORE_DECL
}
#endif
#ifdef NIGHTSHADE_CORE_MGBA
extern "C" {
#define CORE_DECL(name) decltype(retro_##name) mgba_retro_##name
CORE_DECL(api_version); CORE_DECL(init); CORE_DECL(deinit); CORE_DECL(set_environment);
CORE_DECL(set_video_refresh); CORE_DECL(set_audio_sample); CORE_DECL(set_audio_sample_batch);
CORE_DECL(set_input_poll); CORE_DECL(set_input_state); CORE_DECL(get_system_info);
CORE_DECL(get_system_av_info); CORE_DECL(set_controller_port_device); CORE_DECL(load_game);
CORE_DECL(unload_game); CORE_DECL(run); CORE_DECL(reset); CORE_DECL(serialize_size);
CORE_DECL(serialize); CORE_DECL(unserialize); CORE_DECL(get_memory_data); CORE_DECL(get_memory_size);
#undef CORE_DECL
}
#endif
#ifdef NIGHTSHADE_CORE_MELONDSDS
extern "C" {
#define CORE_DECL(name) decltype(retro_##name) melondsds_retro_##name
CORE_DECL(api_version); CORE_DECL(init); CORE_DECL(deinit); CORE_DECL(set_environment);
CORE_DECL(set_video_refresh); CORE_DECL(set_audio_sample); CORE_DECL(set_audio_sample_batch);
CORE_DECL(set_input_poll); CORE_DECL(set_input_state); CORE_DECL(get_system_info);
CORE_DECL(get_system_av_info); CORE_DECL(set_controller_port_device); CORE_DECL(load_game);
CORE_DECL(unload_game); CORE_DECL(run); CORE_DECL(reset); CORE_DECL(serialize_size);
CORE_DECL(serialize); CORE_DECL(unserialize); CORE_DECL(get_memory_data); CORE_DECL(get_memory_size);
#undef CORE_DECL
}
#endif
#ifdef NIGHTSHADE_CORE_FCEUMM
extern "C" {
#define CORE_DECL(name) decltype(retro_##name) fceumm_retro_##name
CORE_DECL(api_version); CORE_DECL(init); CORE_DECL(deinit); CORE_DECL(set_environment);
CORE_DECL(set_video_refresh); CORE_DECL(set_audio_sample); CORE_DECL(set_audio_sample_batch);
CORE_DECL(set_input_poll); CORE_DECL(set_input_state); CORE_DECL(get_system_info);
CORE_DECL(get_system_av_info); CORE_DECL(set_controller_port_device); CORE_DECL(load_game);
CORE_DECL(unload_game); CORE_DECL(run); CORE_DECL(reset); CORE_DECL(serialize_size);
CORE_DECL(serialize); CORE_DECL(unserialize); CORE_DECL(get_memory_data); CORE_DECL(get_memory_size);
#undef CORE_DECL
}
#endif
#ifdef NIGHTSHADE_CORE_MESEN
extern "C" {
#define CORE_DECL(name) decltype(retro_##name) mesen_retro_##name
CORE_DECL(api_version); CORE_DECL(init); CORE_DECL(deinit); CORE_DECL(set_environment);
CORE_DECL(set_video_refresh); CORE_DECL(set_audio_sample); CORE_DECL(set_audio_sample_batch);
CORE_DECL(set_input_poll); CORE_DECL(set_input_state); CORE_DECL(get_system_info);
CORE_DECL(get_system_av_info); CORE_DECL(set_controller_port_device); CORE_DECL(load_game);
CORE_DECL(unload_game); CORE_DECL(run); CORE_DECL(reset); CORE_DECL(serialize_size);
CORE_DECL(serialize); CORE_DECL(unserialize); CORE_DECL(get_memory_data); CORE_DECL(get_memory_size);
#undef CORE_DECL
}
#endif
#ifdef NIGHTSHADE_CORE_MESENS
extern "C" {
void mesens_retro_nightshade_save_files();
#define CORE_DECL(name) decltype(retro_##name) mesens_retro_##name
CORE_DECL(api_version); CORE_DECL(init); CORE_DECL(deinit); CORE_DECL(set_environment);
CORE_DECL(set_video_refresh); CORE_DECL(set_audio_sample); CORE_DECL(set_audio_sample_batch);
CORE_DECL(set_input_poll); CORE_DECL(set_input_state); CORE_DECL(get_system_info);
CORE_DECL(get_system_av_info); CORE_DECL(set_controller_port_device); CORE_DECL(load_game);
CORE_DECL(unload_game); CORE_DECL(run); CORE_DECL(reset); CORE_DECL(serialize_size);
CORE_DECL(serialize); CORE_DECL(unserialize); CORE_DECL(get_memory_data); CORE_DECL(get_memory_size);
#undef CORE_DECL
}
#endif
#ifdef NIGHTSHADE_CORE_BSNES
extern "C" {
void bsnes_retro_nightshade_save_files();
#define CORE_DECL(name) decltype(retro_##name) bsnes_retro_##name
CORE_DECL(api_version); CORE_DECL(init); CORE_DECL(deinit); CORE_DECL(set_environment);
CORE_DECL(set_video_refresh); CORE_DECL(set_audio_sample); CORE_DECL(set_audio_sample_batch);
CORE_DECL(set_input_poll); CORE_DECL(set_input_state); CORE_DECL(get_system_info);
CORE_DECL(get_system_av_info); CORE_DECL(set_controller_port_device); CORE_DECL(load_game);
CORE_DECL(unload_game); CORE_DECL(run); CORE_DECL(reset); CORE_DECL(serialize_size);
CORE_DECL(serialize); CORE_DECL(unserialize); CORE_DECL(get_memory_data); CORE_DECL(get_memory_size);
#undef CORE_DECL
}
#endif
#ifdef NIGHTSHADE_CORE_MEDNAFEN_VB
extern "C" {
#define CORE_DECL(name) decltype(retro_##name) mednafen_vb_retro_##name
CORE_DECL(api_version); CORE_DECL(init); CORE_DECL(deinit); CORE_DECL(set_environment);
CORE_DECL(set_video_refresh); CORE_DECL(set_audio_sample); CORE_DECL(set_audio_sample_batch);
CORE_DECL(set_input_poll); CORE_DECL(set_input_state); CORE_DECL(get_system_info);
CORE_DECL(get_system_av_info); CORE_DECL(set_controller_port_device); CORE_DECL(load_game);
CORE_DECL(unload_game); CORE_DECL(run); CORE_DECL(reset); CORE_DECL(serialize_size);
CORE_DECL(serialize); CORE_DECL(unserialize); CORE_DECL(get_memory_data); CORE_DECL(get_memory_size);
#undef CORE_DECL
}
#endif
#ifdef NIGHTSHADE_CORE_POKEMINI
extern "C" {
bool pokemini_retro_nightshade_exit_save_ram(void* data, std::size_t size);
#define CORE_DECL(name) decltype(retro_##name) pokemini_retro_##name
CORE_DECL(api_version); CORE_DECL(init); CORE_DECL(deinit); CORE_DECL(set_environment);
CORE_DECL(set_video_refresh); CORE_DECL(set_audio_sample); CORE_DECL(set_audio_sample_batch);
CORE_DECL(set_input_poll); CORE_DECL(set_input_state); CORE_DECL(get_system_info);
CORE_DECL(get_system_av_info); CORE_DECL(set_controller_port_device); CORE_DECL(load_game);
CORE_DECL(unload_game); CORE_DECL(run); CORE_DECL(reset); CORE_DECL(serialize_size);
CORE_DECL(serialize); CORE_DECL(unserialize); CORE_DECL(get_memory_data); CORE_DECL(get_memory_size);
#undef CORE_DECL
}
#endif
#ifdef NIGHTSHADE_CORE_SWANSTATION
extern "C" {
#define CORE_DECL(name) decltype(retro_##name) swanstation_retro_##name
CORE_DECL(api_version); CORE_DECL(init); CORE_DECL(deinit); CORE_DECL(set_environment);
CORE_DECL(set_video_refresh); CORE_DECL(set_audio_sample); CORE_DECL(set_audio_sample_batch);
CORE_DECL(set_input_poll); CORE_DECL(set_input_state); CORE_DECL(get_system_info);
CORE_DECL(get_system_av_info); CORE_DECL(set_controller_port_device); CORE_DECL(load_game);
CORE_DECL(unload_game); CORE_DECL(run); CORE_DECL(reset); CORE_DECL(serialize_size);
CORE_DECL(serialize); CORE_DECL(unserialize); CORE_DECL(get_memory_data); CORE_DECL(get_memory_size);
#undef CORE_DECL
}
#endif
#ifdef NIGHTSHADE_CORE_GEARSYSTEM
extern "C" {
#define CORE_DECL(name) decltype(retro_##name) gearsystem_retro_##name
CORE_DECL(api_version); CORE_DECL(init); CORE_DECL(deinit); CORE_DECL(set_environment);
CORE_DECL(set_video_refresh); CORE_DECL(set_audio_sample); CORE_DECL(set_audio_sample_batch);
CORE_DECL(set_input_poll); CORE_DECL(set_input_state); CORE_DECL(get_system_info);
CORE_DECL(get_system_av_info); CORE_DECL(set_controller_port_device); CORE_DECL(load_game);
CORE_DECL(unload_game); CORE_DECL(run); CORE_DECL(reset); CORE_DECL(serialize_size);
CORE_DECL(serialize); CORE_DECL(unserialize); CORE_DECL(get_memory_data); CORE_DECL(get_memory_size);
#undef CORE_DECL
}
#endif
#ifdef NIGHTSHADE_CORE_MEDNAFEN_PCE
extern "C" {
#define CORE_DECL(name) decltype(retro_##name) mednafen_pce_retro_##name
CORE_DECL(api_version); CORE_DECL(init); CORE_DECL(deinit); CORE_DECL(set_environment);
CORE_DECL(set_video_refresh); CORE_DECL(set_audio_sample); CORE_DECL(set_audio_sample_batch);
CORE_DECL(set_input_poll); CORE_DECL(set_input_state); CORE_DECL(get_system_info);
CORE_DECL(get_system_av_info); CORE_DECL(set_controller_port_device); CORE_DECL(load_game);
CORE_DECL(unload_game); CORE_DECL(run); CORE_DECL(reset); CORE_DECL(serialize_size);
CORE_DECL(serialize); CORE_DECL(unserialize); CORE_DECL(get_memory_data); CORE_DECL(get_memory_size);
#undef CORE_DECL
}
#endif
#ifdef NIGHTSHADE_CORE_GW
extern "C" {
#define CORE_DECL(name) decltype(retro_##name) gw_retro_##name
CORE_DECL(api_version); CORE_DECL(init); CORE_DECL(deinit); CORE_DECL(set_environment);
CORE_DECL(set_video_refresh); CORE_DECL(set_audio_sample); CORE_DECL(set_audio_sample_batch);
CORE_DECL(set_input_poll); CORE_DECL(set_input_state); CORE_DECL(get_system_info);
CORE_DECL(get_system_av_info); CORE_DECL(set_controller_port_device); CORE_DECL(load_game);
CORE_DECL(unload_game); CORE_DECL(run); CORE_DECL(reset); CORE_DECL(serialize_size);
CORE_DECL(serialize); CORE_DECL(unserialize); CORE_DECL(get_memory_data); CORE_DECL(get_memory_size);
#undef CORE_DECL
}
#endif
#ifdef NIGHTSHADE_CORE_BLASTEM
extern "C" {
#define CORE_DECL(name) decltype(retro_##name) blastem_retro_##name
CORE_DECL(api_version); CORE_DECL(init); CORE_DECL(deinit); CORE_DECL(set_environment);
CORE_DECL(set_video_refresh); CORE_DECL(set_audio_sample); CORE_DECL(set_audio_sample_batch);
CORE_DECL(set_input_poll); CORE_DECL(set_input_state); CORE_DECL(get_system_info);
CORE_DECL(get_system_av_info); CORE_DECL(set_controller_port_device); CORE_DECL(load_game);
CORE_DECL(unload_game); CORE_DECL(run); CORE_DECL(reset); CORE_DECL(serialize_size);
CORE_DECL(serialize); CORE_DECL(unserialize); CORE_DECL(get_memory_data); CORE_DECL(get_memory_size);
#undef CORE_DECL
}
#endif
#ifdef NIGHTSHADE_CORE_GEOLITH
extern "C" {
#define CORE_DECL(name) decltype(retro_##name) geolith_retro_##name
CORE_DECL(api_version); CORE_DECL(init); CORE_DECL(deinit); CORE_DECL(set_environment);
CORE_DECL(set_video_refresh); CORE_DECL(set_audio_sample); CORE_DECL(set_audio_sample_batch);
CORE_DECL(set_input_poll); CORE_DECL(set_input_state); CORE_DECL(get_system_info);
CORE_DECL(get_system_av_info); CORE_DECL(set_controller_port_device); CORE_DECL(load_game);
CORE_DECL(unload_game); CORE_DECL(run); CORE_DECL(reset); CORE_DECL(serialize_size);
CORE_DECL(serialize); CORE_DECL(unserialize); CORE_DECL(get_memory_data); CORE_DECL(get_memory_size);
#undef CORE_DECL
}
#endif
#ifdef NIGHTSHADE_CORE_MEDNAFEN_SATURN
extern "C" {
#define CORE_DECL(name) decltype(retro_##name) mednafen_saturn_retro_##name
CORE_DECL(api_version); CORE_DECL(init); CORE_DECL(deinit); CORE_DECL(set_environment);
CORE_DECL(set_video_refresh); CORE_DECL(set_audio_sample); CORE_DECL(set_audio_sample_batch);
CORE_DECL(set_input_poll); CORE_DECL(set_input_state); CORE_DECL(get_system_info);
CORE_DECL(get_system_av_info); CORE_DECL(set_controller_port_device); CORE_DECL(load_game);
CORE_DECL(unload_game); CORE_DECL(run); CORE_DECL(reset); CORE_DECL(serialize_size);
CORE_DECL(serialize); CORE_DECL(unserialize); CORE_DECL(get_memory_data); CORE_DECL(get_memory_size);
#undef CORE_DECL
}
#endif
#ifdef NIGHTSHADE_CORE_FLYCAST
extern "C" {
#define CORE_DECL(name) decltype(retro_##name) flycast_retro_##name
CORE_DECL(api_version); CORE_DECL(init); CORE_DECL(deinit); CORE_DECL(set_environment);
CORE_DECL(set_video_refresh); CORE_DECL(set_audio_sample); CORE_DECL(set_audio_sample_batch);
CORE_DECL(set_input_poll); CORE_DECL(set_input_state); CORE_DECL(get_system_info);
CORE_DECL(get_system_av_info); CORE_DECL(set_controller_port_device); CORE_DECL(load_game);
CORE_DECL(unload_game); CORE_DECL(run); CORE_DECL(reset); CORE_DECL(serialize_size);
CORE_DECL(serialize); CORE_DECL(unserialize); CORE_DECL(get_memory_data); CORE_DECL(get_memory_size);
#undef CORE_DECL
}
#endif
#ifdef NIGHTSHADE_CORE_PPSSPP
extern "C" {
#define CORE_DECL(name) decltype(retro_##name) ppsspp_retro_##name
CORE_DECL(api_version); CORE_DECL(init); CORE_DECL(deinit); CORE_DECL(set_environment);
CORE_DECL(set_video_refresh); CORE_DECL(set_audio_sample); CORE_DECL(set_audio_sample_batch);
CORE_DECL(set_input_poll); CORE_DECL(set_input_state); CORE_DECL(get_system_info);
CORE_DECL(get_system_av_info); CORE_DECL(set_controller_port_device); CORE_DECL(load_game);
CORE_DECL(unload_game); CORE_DECL(run); CORE_DECL(reset); CORE_DECL(serialize_size);
CORE_DECL(serialize); CORE_DECL(unserialize); CORE_DECL(get_memory_data); CORE_DECL(get_memory_size);
#undef CORE_DECL
}
#endif
#ifdef NIGHTSHADE_CORE_AZAHAR
extern "C" {
#define CORE_DECL(name) decltype(retro_##name) azahar_retro_##name
CORE_DECL(api_version); CORE_DECL(init); CORE_DECL(deinit); CORE_DECL(set_environment);
CORE_DECL(set_video_refresh); CORE_DECL(set_audio_sample); CORE_DECL(set_audio_sample_batch);
CORE_DECL(set_input_poll); CORE_DECL(set_input_state); CORE_DECL(get_system_info);
CORE_DECL(get_system_av_info); CORE_DECL(set_controller_port_device); CORE_DECL(load_game);
CORE_DECL(unload_game); CORE_DECL(run); CORE_DECL(reset); CORE_DECL(serialize_size);
CORE_DECL(serialize); CORE_DECL(unserialize); CORE_DECL(get_memory_data); CORE_DECL(get_memory_size);
#undef CORE_DECL
}
#endif
#ifdef NIGHTSHADE_CORE_VITA3K
extern "C" {
#define CORE_DECL(name) decltype(retro_##name) vita3k_retro_##name
CORE_DECL(api_version); CORE_DECL(init); CORE_DECL(deinit); CORE_DECL(set_environment);
CORE_DECL(set_video_refresh); CORE_DECL(set_audio_sample); CORE_DECL(set_audio_sample_batch);
CORE_DECL(set_input_poll); CORE_DECL(set_input_state); CORE_DECL(get_system_info);
CORE_DECL(get_system_av_info); CORE_DECL(set_controller_port_device); CORE_DECL(load_game);
CORE_DECL(unload_game); CORE_DECL(run); CORE_DECL(reset); CORE_DECL(serialize_size);
CORE_DECL(serialize); CORE_DECL(unserialize); CORE_DECL(get_memory_data); CORE_DECL(get_memory_size);
#undef CORE_DECL
}
#endif
Retro::Api CoreApi(std::string_view id) {
    Retro::Api api;
    (void)id;
#ifdef NIGHTSHADE_CORE_MUPEN64PLUS_NEXT
    if (id == "mupen64plus_next") {
#define BIND(name) api.name = &mupen64plus_next_retro_##name
    BIND(api_version); BIND(init); BIND(deinit); BIND(set_environment);
    BIND(set_video_refresh); BIND(set_audio_sample); BIND(set_audio_sample_batch);
    BIND(set_input_poll); BIND(set_input_state); BIND(get_system_info);
    BIND(get_system_av_info); BIND(set_controller_port_device); BIND(load_game);
    BIND(unload_game); BIND(run); BIND(reset); BIND(serialize_size); BIND(serialize);
    BIND(unserialize); BIND(get_memory_data); BIND(get_memory_size);
#undef BIND
    }
#endif
#ifdef NIGHTSHADE_CORE_MGBA
    if (id == "mgba") {
#define BIND(name) api.name = &mgba_retro_##name
    BIND(api_version); BIND(init); BIND(deinit); BIND(set_environment);
    BIND(set_video_refresh); BIND(set_audio_sample); BIND(set_audio_sample_batch);
    BIND(set_input_poll); BIND(set_input_state); BIND(get_system_info);
    BIND(get_system_av_info); BIND(set_controller_port_device); BIND(load_game);
    BIND(unload_game); BIND(run); BIND(reset); BIND(serialize_size); BIND(serialize);
    BIND(unserialize); BIND(get_memory_data); BIND(get_memory_size);
#undef BIND
    }
#endif
#ifdef NIGHTSHADE_CORE_MELONDSDS
    if (id == "melondsds") {
#define BIND(name) api.name = &melondsds_retro_##name
    BIND(api_version); BIND(init); BIND(deinit); BIND(set_environment);
    BIND(set_video_refresh); BIND(set_audio_sample); BIND(set_audio_sample_batch);
    BIND(set_input_poll); BIND(set_input_state); BIND(get_system_info);
    BIND(get_system_av_info); BIND(set_controller_port_device); BIND(load_game);
    BIND(unload_game); BIND(run); BIND(reset); BIND(serialize_size); BIND(serialize);
    BIND(unserialize); BIND(get_memory_data); BIND(get_memory_size);
#undef BIND
    }
#endif
#ifdef NIGHTSHADE_CORE_FCEUMM
    if (id == "fceumm") {
#define BIND(name) api.name = &fceumm_retro_##name
    BIND(api_version); BIND(init); BIND(deinit); BIND(set_environment);
    BIND(set_video_refresh); BIND(set_audio_sample); BIND(set_audio_sample_batch);
    BIND(set_input_poll); BIND(set_input_state); BIND(get_system_info);
    BIND(get_system_av_info); BIND(set_controller_port_device); BIND(load_game);
    BIND(unload_game); BIND(run); BIND(reset); BIND(serialize_size); BIND(serialize);
    BIND(unserialize); BIND(get_memory_data); BIND(get_memory_size);
#undef BIND
    }
#endif
#ifdef NIGHTSHADE_CORE_MESEN
    if (id == "mesen") {
#define BIND(name) api.name = &mesen_retro_##name
    BIND(api_version); BIND(init); BIND(deinit); BIND(set_environment);
    BIND(set_video_refresh); BIND(set_audio_sample); BIND(set_audio_sample_batch);
    BIND(set_input_poll); BIND(set_input_state); BIND(get_system_info);
    BIND(get_system_av_info); BIND(set_controller_port_device); BIND(load_game);
    BIND(unload_game); BIND(run); BIND(reset); BIND(serialize_size); BIND(serialize);
    BIND(unserialize); BIND(get_memory_data); BIND(get_memory_size);
#undef BIND
    }
#endif
#ifdef NIGHTSHADE_CORE_MESENS
    if (id == "mesens") {
#define BIND(name) api.name = &mesens_retro_##name
    BIND(api_version); BIND(init); BIND(deinit); BIND(set_environment);
    BIND(set_video_refresh); BIND(set_audio_sample); BIND(set_audio_sample_batch);
    BIND(set_input_poll); BIND(set_input_state); BIND(get_system_info);
    BIND(get_system_av_info); BIND(set_controller_port_device); BIND(load_game);
    BIND(unload_game); BIND(run); BIND(reset); BIND(serialize_size); BIND(serialize);
    BIND(unserialize); BIND(get_memory_data); BIND(get_memory_size);
#undef BIND
    api.save_files = &mesens_retro_nightshade_save_files;
    }
#endif
#ifdef NIGHTSHADE_CORE_BSNES
    if (id == "bsnes") {
#define BIND(name) api.name = &bsnes_retro_##name
    BIND(api_version); BIND(init); BIND(deinit); BIND(set_environment);
    BIND(set_video_refresh); BIND(set_audio_sample); BIND(set_audio_sample_batch);
    BIND(set_input_poll); BIND(set_input_state); BIND(get_system_info);
    BIND(get_system_av_info); BIND(set_controller_port_device); BIND(load_game);
    BIND(unload_game); BIND(run); BIND(reset); BIND(serialize_size); BIND(serialize);
    BIND(unserialize); BIND(get_memory_data); BIND(get_memory_size);
#undef BIND
    api.save_files = &bsnes_retro_nightshade_save_files;
    }
#endif
#ifdef NIGHTSHADE_CORE_MEDNAFEN_VB
    if (id == "mednafen_vb") {
#define BIND(name) api.name = &mednafen_vb_retro_##name
    BIND(api_version); BIND(init); BIND(deinit); BIND(set_environment);
    BIND(set_video_refresh); BIND(set_audio_sample); BIND(set_audio_sample_batch);
    BIND(set_input_poll); BIND(set_input_state); BIND(get_system_info);
    BIND(get_system_av_info); BIND(set_controller_port_device); BIND(load_game);
    BIND(unload_game); BIND(run); BIND(reset); BIND(serialize_size); BIND(serialize);
    BIND(unserialize); BIND(get_memory_data); BIND(get_memory_size);
#undef BIND
    }
#endif
#ifdef NIGHTSHADE_CORE_POKEMINI
    if (id == "pokemini") {
#define BIND(name) api.name = &pokemini_retro_##name
    BIND(api_version); BIND(init); BIND(deinit); BIND(set_environment);
    BIND(set_video_refresh); BIND(set_audio_sample); BIND(set_audio_sample_batch);
    BIND(set_input_poll); BIND(set_input_state); BIND(get_system_info);
    BIND(get_system_av_info); BIND(set_controller_port_device); BIND(load_game);
    BIND(unload_game); BIND(run); BIND(reset); BIND(serialize_size); BIND(serialize);
    BIND(unserialize); BIND(get_memory_data); BIND(get_memory_size);
#undef BIND
    api.exit_save_ram = &pokemini_retro_nightshade_exit_save_ram;
    }
#endif
#ifdef NIGHTSHADE_CORE_SWANSTATION
    if (id == "swanstation") {
#define BIND(name) api.name = &swanstation_retro_##name
    BIND(api_version); BIND(init); BIND(deinit); BIND(set_environment);
    BIND(set_video_refresh); BIND(set_audio_sample); BIND(set_audio_sample_batch);
    BIND(set_input_poll); BIND(set_input_state); BIND(get_system_info);
    BIND(get_system_av_info); BIND(set_controller_port_device); BIND(load_game);
    BIND(unload_game); BIND(run); BIND(reset); BIND(serialize_size); BIND(serialize);
    BIND(unserialize); BIND(get_memory_data); BIND(get_memory_size);
#undef BIND
    }
#endif
#ifdef NIGHTSHADE_CORE_GEARSYSTEM
    if (id == "gearsystem") {
#define BIND(name) api.name = &gearsystem_retro_##name
    BIND(api_version); BIND(init); BIND(deinit); BIND(set_environment);
    BIND(set_video_refresh); BIND(set_audio_sample); BIND(set_audio_sample_batch);
    BIND(set_input_poll); BIND(set_input_state); BIND(get_system_info);
    BIND(get_system_av_info); BIND(set_controller_port_device); BIND(load_game);
    BIND(unload_game); BIND(run); BIND(reset); BIND(serialize_size);
    BIND(serialize); BIND(unserialize); BIND(get_memory_data); BIND(get_memory_size);
#undef BIND
    }
#endif
#ifdef NIGHTSHADE_CORE_MEDNAFEN_PCE
    if (id == "mednafen_pce") {
#define BIND(name) api.name = &mednafen_pce_retro_##name
    BIND(api_version); BIND(init); BIND(deinit); BIND(set_environment);
    BIND(set_video_refresh); BIND(set_audio_sample); BIND(set_audio_sample_batch);
    BIND(set_input_poll); BIND(set_input_state); BIND(get_system_info);
    BIND(get_system_av_info); BIND(set_controller_port_device); BIND(load_game);
    BIND(unload_game); BIND(run); BIND(reset); BIND(serialize_size);
    BIND(serialize); BIND(unserialize); BIND(get_memory_data); BIND(get_memory_size);
#undef BIND
    }
#endif
#ifdef NIGHTSHADE_CORE_GW
    if (id == "gw") {
#define BIND(name) api.name = &gw_retro_##name
    BIND(api_version); BIND(init); BIND(deinit); BIND(set_environment);
    BIND(set_video_refresh); BIND(set_audio_sample); BIND(set_audio_sample_batch);
    BIND(set_input_poll); BIND(set_input_state); BIND(get_system_info);
    BIND(get_system_av_info); BIND(set_controller_port_device); BIND(load_game);
    BIND(unload_game); BIND(run); BIND(reset); BIND(serialize_size);
    BIND(serialize); BIND(unserialize); BIND(get_memory_data); BIND(get_memory_size);
#undef BIND
    }
#endif
#ifdef NIGHTSHADE_CORE_BLASTEM
    if (id == "blastem") {
#define BIND(name) api.name = &blastem_retro_##name
    BIND(api_version); BIND(init); BIND(deinit); BIND(set_environment);
    BIND(set_video_refresh); BIND(set_audio_sample); BIND(set_audio_sample_batch);
    BIND(set_input_poll); BIND(set_input_state); BIND(get_system_info);
    BIND(get_system_av_info); BIND(set_controller_port_device); BIND(load_game);
    BIND(unload_game); BIND(run); BIND(reset); BIND(serialize_size);
    BIND(serialize); BIND(unserialize); BIND(get_memory_data); BIND(get_memory_size);
#undef BIND
    }
#endif
#ifdef NIGHTSHADE_CORE_GEOLITH
    if (id == "geolith") {
#define BIND(name) api.name = &geolith_retro_##name
    BIND(api_version); BIND(init); BIND(deinit); BIND(set_environment);
    BIND(set_video_refresh); BIND(set_audio_sample); BIND(set_audio_sample_batch);
    BIND(set_input_poll); BIND(set_input_state); BIND(get_system_info);
    BIND(get_system_av_info); BIND(set_controller_port_device); BIND(load_game);
    BIND(unload_game); BIND(run); BIND(reset); BIND(serialize_size);
    BIND(serialize); BIND(unserialize); BIND(get_memory_data); BIND(get_memory_size);
#undef BIND
    }
#endif
#ifdef NIGHTSHADE_CORE_MEDNAFEN_SATURN
    if (id == "mednafen_saturn") {
#define BIND(name) api.name = &mednafen_saturn_retro_##name
    BIND(api_version); BIND(init); BIND(deinit); BIND(set_environment);
    BIND(set_video_refresh); BIND(set_audio_sample); BIND(set_audio_sample_batch);
    BIND(set_input_poll); BIND(set_input_state); BIND(get_system_info);
    BIND(get_system_av_info); BIND(set_controller_port_device); BIND(load_game);
    BIND(unload_game); BIND(run); BIND(reset); BIND(serialize_size);
    BIND(serialize); BIND(unserialize); BIND(get_memory_data); BIND(get_memory_size);
#undef BIND
    }
#endif
#ifdef NIGHTSHADE_CORE_FLYCAST
    if (id == "flycast") {
#define BIND(name) api.name = &flycast_retro_##name
    BIND(api_version); BIND(init); BIND(deinit); BIND(set_environment);
    BIND(set_video_refresh); BIND(set_audio_sample); BIND(set_audio_sample_batch);
    BIND(set_input_poll); BIND(set_input_state); BIND(get_system_info);
    BIND(get_system_av_info); BIND(set_controller_port_device); BIND(load_game);
    BIND(unload_game); BIND(run); BIND(reset); BIND(serialize_size);
    BIND(serialize); BIND(unserialize); BIND(get_memory_data); BIND(get_memory_size);
#undef BIND
    }
#endif
#ifdef NIGHTSHADE_CORE_PPSSPP
    if (id == "ppsspp") {
#define BIND(name) api.name = &ppsspp_retro_##name
    BIND(api_version); BIND(init); BIND(deinit); BIND(set_environment);
    BIND(set_video_refresh); BIND(set_audio_sample); BIND(set_audio_sample_batch);
    BIND(set_input_poll); BIND(set_input_state); BIND(get_system_info);
    BIND(get_system_av_info); BIND(set_controller_port_device); BIND(load_game);
    BIND(unload_game); BIND(run); BIND(reset); BIND(serialize_size);
    BIND(serialize); BIND(unserialize); BIND(get_memory_data); BIND(get_memory_size);
#undef BIND
    }
#endif
#ifdef NIGHTSHADE_CORE_AZAHAR
    if (id == "azahar") {
#define BIND(name) api.name = &azahar_retro_##name
    BIND(api_version); BIND(init); BIND(deinit); BIND(set_environment);
    BIND(set_video_refresh); BIND(set_audio_sample); BIND(set_audio_sample_batch);
    BIND(set_input_poll); BIND(set_input_state); BIND(get_system_info);
    BIND(get_system_av_info); BIND(set_controller_port_device); BIND(load_game);
    BIND(unload_game); BIND(run); BIND(reset); BIND(serialize_size);
    BIND(serialize); BIND(unserialize); BIND(get_memory_data); BIND(get_memory_size);
#undef BIND
    }
#endif
#ifdef NIGHTSHADE_CORE_VITA3K
    if (id == "vita3k") {
#define BIND(name) api.name = &vita3k_retro_##name
    BIND(api_version); BIND(init); BIND(deinit); BIND(set_environment);
    BIND(set_video_refresh); BIND(set_audio_sample); BIND(set_audio_sample_batch);
    BIND(set_input_poll); BIND(set_input_state); BIND(get_system_info);
    BIND(get_system_av_info); BIND(set_controller_port_device); BIND(load_game);
    BIND(unload_game); BIND(run); BIND(reset); BIND(serialize_size); BIND(serialize);
    BIND(unserialize); BIND(get_memory_data); BIND(get_memory_size);
#undef BIND
    }
#endif
    return api;
}

class NativeHost final : public Retro::Host {
    struct GuestPad {
        std::int32_t user = -1;
        int handle = -1;
        bool owns_handle = false;
        Data sample = neutral_data();
        Vibration vibration{};

        void StopVibration() {
            if (handle < 0 || (!vibration.large_motor && !vibration.small_motor)) return;
            vibration = {};
            scePadSetVibration(handle, &vibration);
        }

        void ReleaseHandle() {
            StopVibration();
            if (handle >= 0 && owns_handle) scePadClose(handle);
            handle = -1;
            owns_handle = false;
            sample = neutral_data();
        }
    };

public:
    ~NativeHost() override {
        audio.stop();
        for (auto& guest : guest_pads) guest.ReleaseHandle();
        if (pad_handle >= 0) {
            const Vibration off{}; scePadSetVibration(pad_handle, &off);
            if (owns_pad) scePadClose(pad_handle);
        }
        if (owns_users) sceUserServiceTerminate();
        if (texture) batch.delete_texture(texture);
        if (core_texture) batch.delete_texture(core_texture);
        if (cover_texture) batch.delete_texture(cover_texture);
        if (font_texture) batch.delete_texture(font_texture);
    }
    bool Open(const std::string& font_path, const Eden::Preferences& preferences) {
        if (!display.open() || !batch.init()) return Fail("The game display could not open.");
        std::string font_data;
        if (!pe::read_file(font_path, &font_data) || !font.load(font_data))
            return Fail("The pause menu font could not load. Reinstall the Nightshade app files.");
        font_texture = batch.create_font_texture(font);
        if (!font_texture) return Fail("The pause menu font texture could not load.");
        pe::gfx::Image art;
        const auto art_path = (std::filesystem::path(font_path).parent_path().parent_path() / "cores/core-emblems.png").string();
        if (pe::gfx::load_image(art_path, &art) && art.width == 1024 && art.height == 1024)
            core_texture = batch.create_texture(art.width, art.height, art.rgba.data());
        menu_access = {preferences.large_text, preferences.high_contrast, preferences.reduce_motion};
        owns_users = sceUserServiceInitialize(nullptr) == 0;
        if (sceUserServiceGetInitialUser(&initial_user) < 0) return Fail("No signed-in controller user is available.");
        scePadInit();
        pad_handle = scePadGetHandle(initial_user, kPortTypeStandard, 0);
        if (pad_handle < 0) { pad_handle = scePadOpen(initial_user, kPortTypeStandard, 0, nullptr); owns_pad = pad_handle >= 0; }
        if (pad_handle < 0) return Fail("The controller could not be opened.");
        scePadSetVibrationMode(pad_handle, kVibrationModeCompatible);
        ControllerInformation controller{};
        if (scePadGetControllerInformation(pad_handle, &controller) >= 0) touch_info = controller.touchpad;
        mixer.attach_stream(0, &ring);
        mixer.set_stream_gain(0, 1, 0);
        mixer.set_master_gain(preferences.mute ? 0 : preferences.volume / 100.0f);
        mapping = profile_mapping = preferences.mapping;
        menu_select = Retro::PadMask(preferences.menu_bind[Eden::menu_select]);
        menu_select_name = Retro::PadButtonName(preferences.menu_bind[Eden::menu_select]);
        menu_back = Retro::PadMask(preferences.menu_bind[Eden::menu_back]);
        const auto undo_button = preferences.menu_bind[Eden::menu_secondary];
        menu_undo = Retro::PadMask(undo_button);
        menu_undo_name = Retro::PadButtonName(undo_button);
        const auto mapping_button = preferences.menu_bind[Eden::menu_settings];
        menu_mapping = Retro::PadMask(mapping_button);
        menu_mapping_name = Retro::PadButtonName(mapping_button);
        menu_back_name = Retro::PadButtonName(preferences.menu_bind[Eden::menu_back]);
        vibration_enabled = preferences.vibration;
        vibration_percent = preferences.vibration_strength;
        if (!Eden::AudioOutReady() || !audio.start(mixer)) return Fail("The game audio output could not open.");
        ReadPad(); previous_buttons = blocked_buttons = pad.buttons;
        if (system == System::psvita) blocked_touch = pad.touch.count != 0;
        return true;
    }
    void LoadCover(const std::string& path) {
        if (path.empty()) return;
        pe::gfx::Image art;
        try {
            if (!pe::gfx::load_cover_image(path, &art)) return;
        } catch (const std::bad_alloc&) {
            return;
        }
        cover_texture = batch.create_texture(art.width, art.height, art.rgba.data());
        if (glGetError() != GL_NO_ERROR) {
            if (cover_texture) batch.delete_texture(cover_texture);
            cover_texture = 0;
        }
        cover_aspect = static_cast<float>(art.width) / art.height;
    }
    void Video(const Retro::Frame& frame) override {
        if (!Retro::ConvertFrame(frame, rgba)) { Fail("The game produced an invalid video frame."); return; }
        if (!texture || width != frame.width || height != frame.height) {
            if (texture) batch.delete_texture(texture);
            texture = batch.create_texture(frame.width, frame.height, rgba.data());
            width = frame.width; height = frame.height;
            glBindTexture(GL_TEXTURE_2D, texture);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        } else {
            glBindTexture(GL_TEXTURE_2D, texture);
            glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
            glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
        }
        if (!texture || glGetError() != GL_NO_ERROR) Fail("The game frame could not be uploaded.");
    }
    bool SupportsHardware(const retro_hw_render_callback& request) override { return Retro::HardwareGL::Supports(request); }
    bool OpenHardware(const retro_hw_render_callback& request, const retro_game_geometry& geometry) override {
        return hardware.Open(request, geometry);
    }
    bool EnterHardware() override { return hardware.Enter(); }
    bool LeaveHardware() override { return hardware.Leave(); }
    void CloseHardware() override { hardware.Close(); hardware_frame = false; }
    std::uintptr_t HardwareFramebuffer() override { return hardware.Framebuffer(); }
    retro_proc_address_t HardwareProcAddress(const char* name) override { return hardware.ProcAddress(name); }
    void HardwareVideo(unsigned w, unsigned h, bool bottom_left) override {
        width = w; height = h; hardware_frame = true; hardware_bottom_left = bottom_left;
    }
    void Audio(std::span<const std::int16_t> samples, double rate) override {
        activity.Audio(samples);
        if (!resampler.Convert(samples, rate, stereo)) { Fail("The game produced invalid audio timing."); return; }
        const auto frames = stereo.size() / 2;
        dropped_audio += frames - ring.write(stereo.data(), frames);
    }
    void PollInput() override {} // sampled once per presented frame, including while paused
    const char* MappedButtonName(int game_button) const { return Retro::PadButtonName(mapping[game_button]); }
    std::string CoinHint() const {
        return std::string("Left coin ") + MappedButtonName(Eden::game_zl) +
            "    Right coin " + MappedButtonName(Eden::game_zr);
    }
    std::int16_t Input(unsigned port, unsigned device, unsigned index, unsigned id) override {
        if (paused) return 0;
        if (system == System::gamewatch && port == 2 && device == RETRO_DEVICE_POINTER && !index && !blocked_touch)
            return Retro::TouchPointer(game_pad, touch_info, id);
        if (port >= joypad_ports) return 0;
        const auto& sample = port ? guest_pads[port - 1].sample : game_pad;
        if (device == RETRO_DEVICE_ANALOG) return Retro::Analog(sample, index, id);
        if (!port && device == RETRO_DEVICE_POINTER && !index && system == System::nds && !blocked_touch)
            return Retro::DSPointer(game_pad, touch_info, width, height, id);
        // Vita3K uses the mapped L2 button to direct these contacts to the rear panel.
        if (!port && device == RETRO_DEVICE_POINTER && system == System::psvita && !blocked_touch)
            return Retro::VitaPointer(game_pad, touch_info, index, id);
        if (index || device != RETRO_DEVICE_JOYPAD) return 0;
        auto filtered = sample;
        if (!port) filtered.buttons &= ~blocked_buttons;
        auto buttons = Retro::Joypad(filtered, port ? profile_mapping : mapping);
        if (!port) buttons |= pulse_buttons;
        // Gearsystem treats Select as hardware Reset. Keep the game and app pause controls separate.
        if (system == System::mastersystem || system == System::gamegear)
            buttons &= ~(1u << RETRO_DEVICE_ID_JOYPAD_SELECT);
        if (id == RETRO_DEVICE_ID_JOYPAD_MASK) return static_cast<std::int16_t>(buttons);
        return id < 16 ? ((buttons >> id) & 1) : 0;
    }
    bool Rumble(unsigned port, retro_rumble_effect effect, std::uint16_t strength) override {
        if (port >= joypad_ports || effect > RETRO_RUMBLE_WEAK) return false;
        auto* guest = port ? &guest_pads[port - 1] : nullptr;
        const auto handle = guest ? guest->handle : pad_handle;
        if (handle < 0 || (guest && !guest->sample.connected)) return false;
        const auto level = static_cast<std::uint8_t>(vibration_enabled && !paused ?
            (static_cast<unsigned>(strength) * vibration_percent / 100 / 257) : 0);
        auto& motors = guest ? guest->vibration : vibration;
        if (effect == RETRO_RUMBLE_STRONG) motors.large_motor = level;
        else motors.small_motor = level;
        return scePadSetVibration(handle, &motors) >= 0;
    }
    void Message(const std::string& message) override {
        // Core logs can be extremely frequent; the core host's actionable failures
        // are returned through Session::Error(), not painted over gameplay.
        if (message.size() < 512) last_message = message;
    }
    void Notification(const std::string& message) override {
        notification = message.substr(0, 512);
        notification_until = Clock::now() + std::chrono::seconds(3);
    }
    bool OpenGuestPad(GuestPad& guest, std::int32_t user) {
        int handle = scePadGetHandle(user, kPortTypeStandard, 0);
        const bool owns_handle = handle < 0;
        if (owns_handle) handle = scePadOpen(user, kPortTypeStandard, 0, nullptr);
        if (handle < 0 || handle == pad_handle || std::any_of(guest_pads.begin(), guest_pads.end(),
                [&](const GuestPad& other) { return other.handle == handle; })) return false;
        auto sample = neutral_data();
        if (scePadReadState(handle, &sample) < 0 || !is_usable(sample)) {
            if (owns_handle) scePadClose(handle);
            return false;
        }
        guest = {user, handle, owns_handle, sample};
        scePadSetVibrationMode(handle, kVibrationModeCompatible);
        return true;
    }
    void ScanGuestPads(std::span<GuestPad> guests) {
        LoginUserIdList users;
        if (sceUserServiceGetLoginUserIdList(&users) < 0) return;
        // Reserve each assigned port for that user until sign-out, including during a reconnect.
        for (auto& guest : guests) {
            if (guest.user < 0) continue;
            if (std::find(std::begin(users.ids), std::end(users.ids), guest.user) == std::end(users.ids)) {
                guest.ReleaseHandle();
                guest.user = -1;
            } else if (guest.handle < 0) {
                OpenGuestPad(guest, guest.user);
            }
        }
        for (const auto user : users.ids) {
            if (user < 0 || user == initial_user || std::any_of(guests.begin(), guests.end(),
                    [&](const GuestPad& guest) { return guest.user == user; })) continue;
            auto free = std::find_if(guests.begin(), guests.end(), [](const GuestPad& guest) { return guest.user < 0; });
            if (free == guests.end()) break;
            OpenGuestPad(*free, user);
        }
    }
    void ReadGuestPads(Clock::time_point now) {
        if (joypad_ports <= 1) return;
        const auto guests = std::span(guest_pads).first(joypad_ports - 1);
        for (auto& guest : guests) {
            if (guest.handle < 0) continue;
            auto sample = neutral_data();
            if (scePadReadState(guest.handle, &sample) < 0) guest.ReleaseHandle();
            else if (!is_usable(sample)) {
                guest.StopVibration();
                guest.sample = neutral_data();
            } else guest.sample = sample;
        }
        if (now >= next_guest_scan) {
            next_guest_scan = now + std::chrono::seconds(1);
            ScanGuestPads(guests);
        }
    }
    void ReadPad(bool time_controls = false) {
        const bool was_touch = (pad.buttons & kButtonTouchPad) != 0;
        const bool was_connected = pad.connected != 0;
        const auto previous_connection = pad.connected_count;
        pad = neutral_data();
        if (scePadReadState(pad_handle, &pad) < 0 || !is_usable(pad)) pad = neutral_data();
        if (pad.connected && (!was_connected || pad.connected_count != previous_connection)) {
            ControllerInformation controller{}; touch_info = {};
            if (scePadGetControllerInformation(pad_handle, &controller) >= 0) touch_info = controller.touchpad;
        }
        const bool touch_was_blocked = (blocked_buttons & kButtonTouchPad) != 0;
        blocked_buttons &= pad.buttons;
        playback_buttons &= pad.buttons;
        playback_request = Retro::Playback::normal;
        if (!pad.touch.count) blocked_touch = false;
        const bool touch = (pad.buttons & kButtonTouchPad) != 0;
        if (touch && !was_touch) touch_shortcut = false;
        if (touch && (pad.buttons & kButtonL1)) touch_shortcut = true;
        if (time_controls && !paused && touch && !(pad.buttons & kButtonL1) && !(blocked_buttons & kButtonTouchPad)) {
            const auto held = (pad.buttons & (kButtonR2 | kButtonL2 | kButtonLeft)) & (~blocked_buttons | playback_buttons);
            if (held) {
                // Consume the chord until releases, so the guest never sees its trigger or a delayed Select.
                touch_shortcut = true;
                blocked_buttons |= held;
                playback_buttons |= held;
                if (held == kButtonR2) playback_request = Retro::Playback::fast_forward;
                else if (held == kButtonL2) playback_request = Retro::Playback::slow_motion;
                else if (held == kButtonLeft) playback_request = Retro::Playback::rewind;
            }
        }
        game_pad = pad;
        // Delay a touchpad game button until release, so the shared pause chord
        // cannot also press Select inside the emulated game.
        game_pad.buttons &= ~kButtonTouchPad;
        if (was_touch && !touch && !touch_shortcut && (!time_controls || !touch_was_blocked))
            game_pad.buttons |= kButtonTouchPad;
        if (touch && touch_shortcut) game_pad.buttons &= ~kButtonL1;
        ReadGuestPads(Clock::now());
    }
    void SetPlaybackMode(Retro::Playback value) {
        const bool muted = playback != Retro::Playback::normal;
        playback = value;
        const bool mute = value != Retro::Playback::normal;
        if (paused || muted == mute) return;
        audio.stop();
        ring.drain(); resampler.Reset();
        if (!mute && !audio.start(mixer)) Fail("The game audio output could not resume.");
    }
    void Pause(bool value) {
        if (paused == value) return;
        paused = value;
        playback = playback_request = Retro::Playback::normal;
        playback_buttons = 0;
        if (!paused) { blocked_buttons = pad.buttons; blocked_touch = pad.touch.count != 0; }
        audio.stop(); // sole consumer stopped before draining its ring
        ring.drain(); resampler.Reset();
        vibration = {}; scePadSetVibration(pad_handle, &vibration);
        for (auto& guest : guest_pads) guest.StopVibration();
        if (!paused && !audio.start(mixer)) Fail("The game audio output could not resume.");
    }
    bool SupportsSaveStates() const { return system != System::gamewatch && system != System::psp && system != System::n3ds; }
    bool Present(const Retro::Session& session, const std::string& name, const std::string& notice, unsigned selection, unsigned slot,
                 const std::vector<Retro::CoreOption>* settings = nullptr, bool launch_failed = false,
                 bool settings_only = false, bool saving = false, std::optional<unsigned> mapping_row = std::nullopt,
                 bool snapshots_available = false, const SnapshotMenu* snapshots = nullptr,
                 bool achievements_available = false, const AchievementMenu* achievements_menu = nullptr) {
        glClearColor(0.012f, 0.012f, 0.018f, 1); glClear(GL_COLOR_BUFFER_BIT);
        pe::gfx::DrawList list;
        const auto viewport = pe::gfx::fit_viewport(display.width(), display.height());
        const auto frame_texture = hardware_frame ? hardware.Texture() : texture;
        if (frame_texture) {
            pe::gfx::Rect placement;
            const auto integer = session.IntegerScaling() ?
                Retro::IntegerFrameBounds(width, height, display.width(), display.height()) : std::nullopt;
            if (integer) {
                placement = {(integer->x - viewport.offset_x) / viewport.scale,
                             (integer->y - viewport.offset_y) / viewport.scale,
                             integer->width / viewport.scale, integer->height / viewport.scale};
            } else {
                double aspect = session.AV().geometry.aspect_ratio;
                if (!std::isfinite(aspect) || aspect <= 0) aspect = static_cast<double>(width) / height;
                float w = 1920, h = static_cast<float>(w / aspect);
                if (h > 1080) { h = 1080; w = static_cast<float>(h * aspect); }
                placement = {(1920 - w) / 2, (1080 - h) / 2, w, h};
            }
            pe::gfx::Rect uv{0, 0, 1, 1};
            if (hardware_frame) {
                uv.w = static_cast<float>(width) / hardware.Width();
                uv.h = static_cast<float>(height) / hardware.Height();
                if (hardware_bottom_left) { uv.y = uv.h; uv.h = -uv.h; }
            }
            const auto filter = session.PictureFilter();
            if (filter == Retro::ScreenFilter::off) list.image(frame_texture, placement, uv, pe::gfx::Color::rgb(0xffffff));
            else list.filtered_image(frame_texture, placement, uv, width, height, filter == Retro::ScreenFilter::lcd);
        }
        using pe::gfx::Color;
        const auto text = [&](std::string_view s, float x, float y, float size, unsigned color, float width = 0,
                              float alpha = 1.0f) {
            const float grown = menu_access.Grown(size);
            const auto ink = Color::rgb(menu_access.contrast ? 0xffffff : color, alpha);
            if (width > 0)
                list.text(font, font_texture, font.fit(s, grown, width), x, y, grown, ink);
            else
                list.text(font, font_texture, s, x, y, grown, ink);
        };
        const auto paragraph = [&](std::string_view s, float x, float y, float width, float step, unsigned color) {
            const auto lines = font.wrap(s, menu_access.Grown(20), width);
            for (std::size_t i = 0; i < std::min<std::size_t>(3, lines.size()); ++i)
                text(lines[i], x, y + i * menu_access.Grown(step), 20, color);
        };
        const auto panel = [&](pe::gfx::Rect rect, float radius) {
            if (menu_access.contrast)
                list.bordered_rect(rect, radius, Color::rgb(0x0a090e), 2, Color::rgb(0xa9a5af));
            else
                list.rounded_rect(rect, radius, Color::rgb(0x16151d));
        };
        const auto focus = [&](pe::gfx::Rect rect, float radius) { DrawPauseFocus(list, rect, radius, menu_access); };
        enum class HelpPage { hidden, actions, game_options, system_options };
        const auto page = !paused || achievements_menu || snapshots || mapping_row ? HelpPage::hidden :
            !settings ? HelpPage::actions : option_scope == Retro::OptionScope::system ?
            HelpPage::system_options : HelpPage::game_options;
        const auto now = Clock::now();
        const float elapsed = std::chrono::duration<float>(now - last_help_frame).count();
        last_help_frame = now;
        if (static_cast<unsigned>(page) != last_help_page) {
            last_help_page = static_cast<unsigned>(page);
            help_motion = {};
            help_scroll = 0;
        }
        struct PauseRow { std::string label, value; std::string_view help; };
        const auto draw_rows = [&](unsigned count, pe::gfx::Rect area, float pitch, const auto& describe) {
            help_motion.Step(selection, elapsed, menu_access.still);
            std::vector<float> heights(count, pitch);
            const float line_height = menu_access.Grown(24.0f);
            const auto measure = [&](unsigned index) -> std::vector<std::string> {
                const float mix = help_motion.Mix(index);
                if (index >= count || mix < .01f) return {};
                const auto help = describe(index).help;
                if (help.empty()) return {};
                auto lines = font.wrap(help, menu_access.Grown(20), area.w - 62);
                if (lines.size() > 3) lines.resize(3);
                heights[index] += lines.size() * line_height * mix;
                return lines;
            };
            const auto current = measure(help_motion.current);
            const auto previous = measure(help_motion.previous);
            const auto position = KeepPauseRowVisible(heights, selection, area.h, help_scroll);
            help_scroll = position.scroll;
            list.push_clip({area.x, area.y, area.w, area.h});
            float y = area.y - help_scroll;
            for (unsigned i = 0; i < count && y < area.y + area.h; ++i) {
                const float height = heights[i];
                if (y + height > area.y) {
                    const auto row = describe(i);
                    if (i == selection) focus({area.x + 2, y, area.w - 14, height - 10}, 10);
                    const float label_y = y + (pitch - 12) / 2 + menu_access.Grown(10);
                    text(row.label, area.x + 29, label_y, 25, 0xffffff,
                         row.value.empty() ? area.w - 62 : area.w * .50f);
                    if (!row.value.empty()) text(row.value, area.x + area.w * .57f, label_y, 23, 0xa4e1c8, area.w * .39f);
                    const float mix = help_motion.Mix(i);
                    const auto& lines = i == help_motion.current ? current : previous;
                    if (mix >= .01f && !lines.empty()) {
                        const float inset = menu_access.Grown(22.0f);
                        list.push_clip({area.x + 14, y + pitch - inset, area.w - 36, height - pitch + inset - 4});
                        for (std::size_t line = 0; line < lines.size(); ++line)
                            text(lines[line], area.x + 29, y + pitch + line * line_height + 6 * (1 - mix),
                                 20, 0xc9c3d1, area.w - 62, mix * mix);
                        list.pop_clip();
                    }
                }
                y += height;
            }
            list.pop_clip();
            if (position.height > area.h) {
                const float scale = area.h / position.height;
                list.rounded_rect({area.x + area.w - 5, area.y + help_scroll * scale, 3,
                                   area.h * scale}, 1.5f, Color::rgb(menu_access.contrast ? 0xffffff : 0x7b6876));
            }
        };
        if (paused && achievements_menu) {
            list.rounded_rect({0, 0, 1920, 1080}, 0, Color::rgb(0x08080e, menu_access.PanelAlpha(.88f)));
            panel({380, 220, 1160, 620}, 24);
            text("RetroAchievements", 450, 310, 34, 0xffffff, 1020);
            text(name, 450, 366, 25, 0xc9c3d1, 1020);
            if (!achievements_menu->connecting) {
                text(achievements_menu->hardcore ? "Hardcore" : "Softcore", 450, 460, 30, 0xa4e1c8, 1020);
                paragraph(achievements_menu->hardcore ? "Hardcore disables save states for this session." :
                    "Softcore keeps save states available.", 450, 519, 1020, 25, 0xc9c3d1);
                text("Sign-in shares your cartridge hash and achievement activity with the service.",
                     450, 571, 22, 0xc9c3d1, 1020);
                text(std::string(menu_select_name) + " signs in and starts", 450, 735, 22, 0xffffff, 510);
                text("Left or Right changes mode", 990, 735, 22, 0xc9c3d1, 500);
            }
            if (!achievements_menu->notice.empty()) paragraph(achievements_menu->notice, 450, 620, 1020, 24, 0xffb46c);
            text(std::string(menu_back_name) + " cancels", 450, 785, 22, 0xc9c3d1, 650);
        } else if (paused && snapshots) {
            list.rounded_rect({0, 0, 1920, 1080}, 0, Color::rgb(0x08080e, menu_access.PanelAlpha(.88f)));
            panel({380, 220, 1160, 620}, 24);
            text("Save snapshots", 450, 310, 34, 0xffffff, 1020);
            text(name, 450, 366, 25, 0xc9c3d1, 1020);
            if (snapshots->confirmed_snapshot) {
                text("Restore this snapshot?", 450, 445, 28, 0xffffff, 1020);
                text(kSnapshotEntries[snapshots->selection].label, 450, 502, 24, 0xa4e1c8, 1020);
                paragraph("Nightshade keeps a recovery copy of the current save before replacing it.",
                          450, 565, 1020, 28, 0xc9c3d1);
                text(std::string(menu_select_name) + " restores", 450, 730, 22, 0xffffff, 510);
                text(std::string(menu_back_name) + " cancels", 970, 730, 22, 0xc9c3d1, 500);
            } else {
                for (unsigned row = 0; row < kSnapshotEntries.size(); ++row) {
                    const float y = 402 + row * 74;
                    if (row == snapshots->selection) focus({432, y, 1056, 66}, 10);
                    text(kSnapshotEntries[row].label, 455, y + 42, 25, 0xffffff, 720);
                    if (!snapshots->available[row]) text("Unavailable", 1130, y + 42, 22, 0xc9c3d1, 338);
                }
                if (!snapshots->notice.empty()) paragraph(snapshots->notice, 450, 652, 1020, 25, 0xffb46c);
                text(std::string(menu_select_name) + " selects a snapshot", 450, 770, 22, 0xc9c3d1, 510);
                text(std::string(menu_back_name) + " goes back", 970, 770, 22, 0xc9c3d1, 500);
            }
        } else if (paused && mapping_row) {
            const auto& feedback = notice.empty() ? session.PlayerOneMappingWarning() : notice;
            DrawClassicMappingView(list, font, font_texture, menu_access, name, mapping, *mapping_row,
                                   menu_undo_name, menu_back_name, feedback);
        } else if (paused && settings) {
            list.rounded_rect({0, 0, 1920, 1080}, 0, Color::rgb(0x08080e, menu_access.PanelAlpha(.88f)));
            panel({300, 95, 1320, 900}, 24);
            const bool defaults = option_scope == Retro::OptionScope::system;
            text(defaults ? "SYSTEM DEFAULTS" : "GAME SETTINGS", 360, 155, 22, 0xef5275);
            text(defaults ? Describe(system).name : std::string_view(name), 360, 205, 30, 0xffffff, 1190);
            text(defaults ? "Used for this system and player. Changes apply next launch." :
                 "Saved for this game and player. Changes apply next launch.", 360, 249, 21, 0xc9c3d1, 1190);
            const unsigned count = static_cast<unsigned>(settings->size()) + 2;
            draw_rows(count, {348, 282, 1228, 414}, 68, [&](unsigned row) -> PauseRow {
                if (!row || row == count - 1) {
                    const char* reset = defaults ? "Reset system defaults to factory values" :
                        session.HasSystemDefaults() ? "Reset game settings to system defaults" : "Reset game settings to Nightshade defaults";
                    const char* back = defaults ? "Back to Game settings" : settings_only ? "Back to Library" :
                        launch_failed ? "Back to launch recovery" : "Back to pause menu";
                    return {row ? reset : back, {}, {}};
                }
                const auto& option = (*settings)[row - 1];
                const auto choice = std::find_if(option.values.begin(), option.values.end(), [&](const auto& value) { return value.value == option.next_launch; });
                const auto& label = choice == option.values.end() ? option.next_launch : choice->label;
                const auto description = option.description.empty() ?
                    std::string_view{"Choose the value to use when this game starts again."} : std::string_view{option.description};
                return {option.label, option.inherits_system_default ? "System default (" + label + ")" : label, description};
            });
            if (selection && selection <= settings->size()) {
                const auto& option = (*settings)[selection - 1];
                const auto category = option.category.empty() ? "Emulator settings" : option.category;
                text(category + "  /  " + std::to_string(selection) + " of " + std::to_string(settings->size()),
                     360, 728, 20, 0xef5275, 1190);
            }
            const char* back = defaults ? "Game settings" : settings_only ? "Library" : launch_failed ? "launch recovery" : "pause menu";
            text(std::string("Left / Right: change    L1 / R1: category    Back: ") + back, 360, 880, 21, 0xc9c3d1, 1190);
            std::string shortcuts;
            if (snapshots_available) shortcuts = std::string(menu_undo_name) + " opens Save snapshots";
            if (session.HasSystemDefaults()) {
                if (!shortcuts.empty()) shortcuts += "    ";
                shortcuts += std::string(menu_mapping_name) + (defaults ? " opens Game settings" : " opens System defaults");
            }
            if (achievements_available) {
                if (!shortcuts.empty()) shortcuts += "    ";
                shortcuts += "R3 opens Achievements";
            }
            if (!shortcuts.empty()) text(shortcuts, 360, 842, 21, 0xc9c3d1, 1190);
            if (!notice.empty()) text(notice, 360, 934, 20, 0xffb46c, 1190);
        } else if (paused) {
            DrawPauseShell(list, font, font_texture, name, menu_access);
            if (saving) text("Saving game...", 1040, 220, 22, 0xa4e1c8, 410);
            else if (!launch_failed) {
                switch (session.SaveStatus()) {
                case Retro::SaveReadiness::unavailable: break;
                case Retro::SaveReadiness::current: text("No game save pending", 1040, 220, 22, 0xa4e1c8, 410); break;
                case Retro::SaveReadiness::pending: text("Game save pending", 1040, 220, 22, 0xc9c3d1, 410); break;
                case Retro::SaveReadiness::failed: text("Last game save failed", 1040, 220, 22, 0xffb46c, 410); break;
                }
            }
            const bool save_states = SupportsSaveStates() && session.AllowsSaveStates();
            std::vector<PauseRow> rows;
            if (launch_failed) rows = {
                {"Retry launch", {}, {}},
                {"Game settings", {}, "Changes take effect on the next launch."},
                {"Return to Library", {}, {}}};
            else {
                rows.push_back({"Resume game", {}, {}});
                if (save_states) {
                    rows.push_back({"Save state - slot " + std::to_string(slot + 1), {}, "Replaces any state already in this slot."});
                    rows.push_back({"Load state - slot " + std::to_string(slot + 1), {}, "You can undo a successful load from the pause menu."});
                }
                const bool temporary = system == System::psp || system == System::n3ds || system == System::psvita;
                rows.push_back({temporary ? "Return to Library" : "Save and return to Library", {},
                                temporary ? "" : "The game stays open if saving fails."});
                if (system == System::fds) {
                    rows.push_back({"Insert / eject disk", {}, "The game stays open while you change disks."});
                    rows.push_back({"Select next disk side (eject first)", {}, "Insert the disk again to use the selected side."});
                }
                rows.push_back({"Game settings", {}, "Changes take effect on the next launch."});
            }
            draw_rows(static_cast<unsigned>(rows.size()), {458, 330, 1008, 390}, rows.size() > 5 ? 58 : 72,
                      [&](unsigned row) -> const PauseRow& { return rows[row]; });
            text(launch_failed ? "Select: choose    Back: return to Library" : save_states ?
                "Left / Right: state slot    Select: choose    Back: resume" : "Select: choose    Back: resume",
                470, 785, 22, 0xc9c3d1, 980);
            if (system == System::nds && !launch_failed) {
                const auto hint = std::string("Stylus: touchpad / right stick + ") + MappedButtonName(Eden::game_zr) +
                    "    Layout: " + MappedButtonName(Eden::game_right_stick);
                text(hint, 470, 750, 20, 0xc9c3d1, 980);
            } else if (system == System::vs && !launch_failed) {
                text(CoinHint(), 470, 750, 20, 0xc9c3d1, 980);
            }
            if (!launch_failed && save_states) {
                const bool can_undo_load = session.CanUndoLoadState();
                text(can_undo_load ? std::string("Press ") + menu_undo_name + " to undo the last load." : "Load a save state to enable Undo.",
                     470, 817, 20, can_undo_load ? 0xffffff : 0xc9c3d1, 980);
            }
            if (!launch_failed && !session.OptionsFile().empty())
                text(std::string(menu_mapping_name) + " opens Button mapping", 1050, 817, 20, 0xc9c3d1, 400);
            const float notice_y = !launch_failed && save_states ? 855 : 835;
            if (!pad.connected)
                text("Controller disconnected. Reconnect to continue.", 470, notice_y, 22, 0xffb46c, 980);
            else if (!notice.empty())
                paragraph(notice, 470, notice_y, 980, 26, 0xffb46c);
        } else if (Clock::now() < notification_until && !notification.empty()) {
            list.rounded_rect({240, 970, 1440, 75}, 12, Color::rgb(0x101018, menu_access.PanelAlpha(.9f)));
            text(notification, 270, 1018, 26, 0xffffff, 1380);
        } else if (playback != Retro::Playback::normal) {
            const char* label = playback == Retro::Playback::fast_forward ? "Fast-forward 2×" :
                playback == Retro::Playback::slow_motion ? "Slow motion ½×" : "Rewind";
            list.rounded_rect({1480, 970, 360, 75}, 12, Color::rgb(0x101018, menu_access.PanelAlpha(.9f)));
            text(label, 1508, 1018, 26, 0xffffff, 300);
        } else if (Clock::now() < hint_until) {
            list.rounded_rect({515, 980, 890, 65}, 12, Color::rgb(0x101018, menu_access.PanelAlpha(.85f)));
            if (system == System::psvita) {
                text(std::string("Touchpad: front    ") + MappedButtonName(Eden::game_zl) +
                     " + touch: rear    Touchpad + L1: pause", 550, 1022, 22, 0xffffff, 820);
            } else {
                text(system == System::vs ? CoinHint() + "    Touchpad + L1 to pause" :
                     "Your Nightshade button mapping applies. Touchpad + L1: pause", 550, 1022, 22, 0xffffff, 820);
            }
        }
        if (cover_texture && paused && !launch_failed && !settings_only && !settings && !snapshots && !achievements_menu) {
            const float cover_width = std::min(242.0f, 324.0f * cover_aspect);
            const float cover_height = cover_width / cover_aspect;
            list.image(cover_texture, {1720 - cover_width / 2, 540 - cover_height / 2, cover_width, cover_height},
                       {0, 0, 1, 1}, Color::rgb(0xffffff));
        }
        const auto core = Describe(system).core;
        if (core_texture && (core == "mgba" || core == "fceumm" || core == "bsnes" || core == "melondsds") &&
            (paused || Clock::now() < hint_until)) {
            const bool running = !paused && !launch_failed && !settings_only;
            const unsigned cell = core == "melondsds" ? 3 : core == "bsnes" ? 2 : core == "fceumm" ? 1 : 0;
            constexpr unsigned colors[]{0xc4f343, 0xff815c, 0xbd94ff, 0x4bdbe3};
            constexpr const char* names[]{"mGBA", "FCEUmm", "bsnes", "melonDS DS"};
            const unsigned tint = launch_failed ? 0xffb46c : colors[cell];
            const char* state = settings_only ? "SETTINGS" : launch_failed ? "RECOVERY" : paused ? "PAUSED" : "RUNNING";
            const float x = paused ? 165.0f : 100.0f, y = paused ? 485.0f : 108.0f;
            if (!paused) list.rounded_rect({28, 30, 340, 148}, 20, Color::rgb(0x101018, menu_access.PanelAlpha(.88f)));
            const float glow = activity.Glow(running, menu_access.still);
            list.circle(x, y, 69, Color::rgb(tint, glow * .2f));
            list.ring(x, y, 64, menu_access.contrast ? 4 : 2,
                      menu_access.contrast ? Color::rgb(0xffffff) : Color::rgb(tint, glow + .18f));
            if (running) {
                const float phase = activity.Phase(running, menu_access.still) * 6.2831853f;
                list.circle(x + 64 * std::cos(phase), y + 64 * std::sin(phase), 4, Color::rgb(tint));
            }
            list.image(core_texture, {x - 62, y - 62, 124, 124},
                       {(cell % 2) * .5f, (cell / 2) * .5f, .5f, .5f}, pe::gfx::Color::rgb(0xffffff));
            text(names[cell], paused ? x - 70 : 185, paused ? y + 100 : 94, 22, 0xffffff, 160);
            text(state, paused ? x - 70 : 185, paused ? y + 132 : 126, 17, tint, 160);
        }
        batch.sync_font_texture(font_texture, font);
        batch.draw(list, viewport, display.width(), display.height());
        return display.swap() || Fail("The game display stopped presenting frames.");
    }
    bool Fail(const std::string& reason) { error = reason; return false; }
    pe::ps5::Display display;
    pe::gfx::GlBatch batch;
    pe::gfx::Font font;
    pe::audio::StreamRing ring{4096}; // about 85 ms maximum, never an unbounded audio queue
    pe::audio::Mixer mixer;
    pe::ps5::AudioOut audio;
    Retro::Resampler resampler;
    Retro::HardwareGL hardware;
    bool hardware_frame = false, hardware_bottom_left = false;
    std::vector<float> stereo;
    std::vector<std::uint8_t> rgba;
    std::uint32_t texture = 0, font_texture = 0, core_texture = 0, previous_buttons = 0, blocked_buttons = 0;
    std::uint32_t cover_texture = 0;
    float cover_aspect = 1.0f;
    CoreActivity activity;
    PauseMenuAccess menu_access;
    PauseHelpMotion help_motion;
    Clock::time_point last_help_frame = Clock::now();
    float help_scroll = 0;
    unsigned last_help_page = 0;
    unsigned width = 0, height = 0, vibration_percent = 100;
    std::uint64_t dropped_audio = 0;
    bool paused = false, owns_pad = false, owns_users = false, vibration_enabled = true;
    Retro::OptionScope option_scope = Retro::OptionScope::game;
    System system = System::gb;
    unsigned pulse_buttons = 0;
    unsigned joypad_ports = 1;
    std::int32_t initial_user = -1;
    int pad_handle = -1;
    Data pad = neutral_data(), game_pad = neutral_data();
    Eden::ButtonMapping mapping = Eden::kDefaultMapping, profile_mapping = Eden::kDefaultMapping;
    std::uint32_t menu_select = kButtonCross, menu_back = kButtonCircle, menu_undo = kButtonSquare;
    std::uint32_t menu_mapping = kButtonTriangle;
    const char* menu_undo_name = "Square";
    const char* menu_select_name = "Cross";
    const char* menu_mapping_name = "Triangle";
    const char* menu_back_name = "Circle";
    bool touch_shortcut = false;
    std::uint32_t playback_buttons = 0;
    Retro::Playback playback = Retro::Playback::normal;
    Retro::Playback playback_request = Retro::Playback::normal;
    bool blocked_touch = false;
    TouchpadInformation touch_info{};
    Vibration vibration{};
    std::array<GuestPad, Retro::kMaxJoypadPorts - 1> guest_pads;
    Clock::time_point next_guest_scan{};
    std::string error, last_message, notification;
    Clock::time_point notification_until{};
    Clock::time_point hint_until = Clock::now() + std::chrono::seconds(6);
};
std::string RunPresentedSession(const Game& game, Retro::Launch launch,
                                const std::string& font_path, const Eden::Preferences& preferences,
                                const std::function<bool()>& remember, bool settings_only = false,
                                std::optional<Compatibility::Draft>* report = nullptr,
                                const std::function<void(unsigned, bool, std::span<const std::uint8_t>)>& record_activity = {},
                                bool resume_frame = false, const std::string& selected_cover = {}) {
    if (report) report->reset();
    launch.compatibility_report = report != nullptr;
    NativeHost host;
    host.system = game.system;
    if (!settings_only) host.joypad_ports = Retro::JoypadPorts(launch.core_id, game.system);
    if (!host.Open(font_path, preferences)) return host.error;
    if (!settings_only) host.LoadCover(selected_cover.empty() ? game.cover : selected_cover);
    // Beetle VB can translate libretro's right analog stick to the cartridge's second D-pad.
    if (game.system == System::virtualboy) launch.options.try_emplace("vb_right_analog_to_digital", "enabled");
    if (game.system == System::ps1 && launch.core_id == "swanstation") {
        launch.options["swanstation_CPU_ExecutionMode"] = "Interpreter";
        launch.options["swanstation_GPU_Renderer"] = "Software";
        launch.options["swanstation_MemoryCards_Card1Type"] = "Libretro";
        launch.options["swanstation_MemoryCards_Card2Type"] = "None";
    }
    if (game.system == System::pcengine && launch.core_id == "mednafen_pce")
        launch.options.try_emplace("pce_disable_softreset", "enabled");
#if NIGHTSHADE_ENABLE_ACHIEVEMENTS
    std::unique_ptr<Achievements::Client> achievement_client;
    std::unique_ptr<Achievements::HttpService> achievement_http;
    std::optional<Retro::AchievementCartridge> achievement_cartridge;
#endif
    Retro::Session session(host);
    const auto api = CoreApi(launch.core_id);
    bool inspect = settings_only;
#if defined(NIGHTSHADE_CORE_MUPEN64PLUS_NEXT_INTERPRETER_ONLY) && NIGHTSHADE_CORE_MUPEN64PLUS_NEXT_INTERPRETER_ONLY
    const bool n64 = game.system == System::n64;
    inspect = inspect || n64;
#endif
    if (inspect && !session.InspectOptions(api, launch)) return session.Error();
#if defined(NIGHTSHADE_CORE_MUPEN64PLUS_NEXT_INTERPRETER_ONLY) && NIGHTSHADE_CORE_MUPEN64PLUS_NEXT_INTERPRETER_ONLY
    if (n64) {
        // Check advertised settings before any cartridge or old option starts the core.
        const auto options = session.Options();
        const auto cpu = std::find_if(options.begin(), options.end(), [](const auto& option) {
            return option.key == kN64CpuOption;
        });
        if (cpu == options.end() || cpu->values.empty() ||
            !std::all_of(cpu->values.begin(), cpu->values.end(), [](const auto& value) {
                return value.value == kN64CachedInterpreter || value.value == kN64PureInterpreter;
            }))
            return "The Nintendo 64 core did not report interpreter-only CPU settings.";
    }
#endif
    bool running = !settings_only && (resume_frame ? session.OpenForContinue(api, launch) : session.Open(api, launch));
    if (resume_frame && !running) return session.Error();
    if (running) host.mapping = session.PlayerOneMapping().value_or(host.profile_mapping);
    if (settings_only && session.Options().empty()) return "This emulator does not expose game settings before launch.";
    if (!running && session.Options().empty()) return session.Error();
    std::string launch_problem = running || settings_only ? std::string{} : session.Error();
    std::string notice = settings_only ? session.OptionsWarning() : launch_problem;
    if (!running) host.Pause(true);
    unsigned selection = 0, slot = 0;
    unsigned option_selection = 0;
    std::optional<unsigned> mapping_row;
    std::optional<SnapshotMenu> snapshot_menu;
    std::optional<AchievementMenu> achievement_menu;
    bool snapshot_shortcut = settings_only && game.system != System::psp && game.system != System::n3ds &&
        game.system != System::psvita && !launch.save_profile_key.empty();
    bool achievement_shortcut = snapshot_shortcut && Retro::AchievementConsole(game.system) != 0;
    bool options_open = settings_only, reset_confirmation = false;
    auto options = session.Options();
    const auto scope_settings = [&](Retro::OptionScope scope) {
        host.option_scope = scope;
        options = session.Options(scope);
        option_selection = 0;
        reset_confirmation = false;
        notice = scope == Retro::OptionScope::system ? session.SystemOptionsWarning() : session.OptionsWarning();
    };
#if NIGHTSHADE_ENABLE_ACHIEVEMENTS
    const auto stop_achievement_setup = [&] {
        achievement_http.reset();
        achievement_client.reset();
        achievement_cartridge.reset();
        if (achievement_menu) achievement_menu->connecting = false;
    };
#endif
    bool history_saved = false;
    bool clean_return = false, exit_saved = false;
    Clock::duration play_time{};
    auto next_frame = Clock::now();
    auto activity_tick = next_frame;
    auto autosave = next_frame + std::chrono::seconds(30);
    while (host.error.empty()) {
        const auto now = Clock::now();
        if (history_saved && !host.paused) play_time += now - activity_tick;
        activity_tick = now;
        if (host.audio.errors() > 20) { host.error = "The game audio output stopped responding."; break; }
        host.ReadPad(running && session.TimeControlsEnabled());
        const auto pressed = host.pad.buttons & ~host.previous_buttons;
        constexpr auto pause_chord = kButtonTouchPad | kButtonL1;
        const bool pause_pressed = (host.pad.buttons & pause_chord) == pause_chord &&
                                   (host.previous_buttons & pause_chord) != pause_chord;
        host.previous_buttons = host.pad.buttons;
        if (!host.pad.connected) host.Pause(true);
        if (pause_pressed && running) {
#if NIGHTSHADE_ENABLE_ACHIEVEMENTS
            if (!host.paused && achievement_client && !achievement_client->CanPause()) {
                host.Notification("Keep playing briefly before pausing in Hardcore mode.");
            } else
#endif
            {
                if (host.option_scope == Retro::OptionScope::system) scope_settings(Retro::OptionScope::game);
                options_open = false; mapping_row.reset(); host.Pause(!host.paused);
            }
        }
#if NIGHTSHADE_ENABLE_ACHIEVEMENTS
        if (achievement_http) achievement_http->Poll();
        if (running && achievement_client) {
            if (const auto award = achievement_client->TakeAward())
                host.Notification("Achievement unlocked: " + award->title);
        }
        if (host.paused && achievement_menu) {
            using Achievements::Mode;
            using Achievements::ServiceState;
            auto& menu = *achievement_menu;
            if (pressed & host.menu_back) {
                stop_achievement_setup();
                achievement_menu.reset();
            } else if (menu.connecting && achievement_client) {
                const auto state = achievement_client->State();
                if (state == ServiceState::sign_in_failed || state == ServiceState::game_unavailable) {
                    menu.notice = state == ServiceState::sign_in_failed ? "RetroAchievements could not sign in. Check your account and connection." :
                        "RetroAchievements could not identify this cartridge.";
                    stop_achievement_setup();
                } else if (state == ServiceState::ready) {
                    menu.notice = "Checking this cartridge's achievement set...";
                    if (!achievement_client->BeginCartridgeHash(achievement_cartridge->console, achievement_cartridge->service_hash)) {
                        menu.notice = "This cartridge could not be identified for achievements.";
                        stop_achievement_setup();
                    }
                } else if (const auto set = achievement_client->PreparedSet()) {
                    const Retro::AchievementLaunch achievement_launch{*achievement_client, achievement_cartridge->console,
                        menu.hardcore ? Mode::hardcore : Mode::softcore, *set, achievement_cartridge->content};
                    if (!session.Open(api, launch, &achievement_launch)) {
                        menu.notice = session.Error();
                        stop_achievement_setup();
                    } else {
                        running = true;
                        settings_only = options_open = snapshot_shortcut = achievement_shortcut = false;
                        host.joypad_ports = Retro::JoypadPorts(launch.core_id, game.system);
                        host.mapping = session.PlayerOneMapping().value_or(host.profile_mapping);
                        host.Pause(false);
                        scope_settings(Retro::OptionScope::game);
                        achievement_menu.reset();
                        achievement_cartridge.reset();
                        autosave = Clock::now() + std::chrono::seconds(30);
                    }
                }
            } else if (pressed & (kButtonLeft | kButtonRight)) {
                menu.hardcore = !menu.hardcore;
                menu.notice.clear();
            } else if (pressed & host.menu_select) {
                Retro::Session probe(host);
                achievement_cartridge = probe.InspectAchievementCartridge(api, launch);
                if (!achievement_cartridge) {
                    menu.notice = probe.Error();
                } else {
                    const auto username = ReadAchievementField(u"RetroAchievements username", false);
                    auto password = username ? ReadAchievementField(u"RetroAchievements password", true) : std::nullopt;
                    if (username && password) {
                        achievement_client = std::make_unique<Achievements::Client>(menu.hardcore ? Mode::hardcore : Mode::softcore);
                        const bool started = achievement_client->BeginSignIn(*username, *password);
                        for (volatile char* at = password->data(); at != password->data() + password->size(); ++at) *at = 0;
                        if (started) {
                            achievement_http = std::make_unique<Achievements::HttpService>(*achievement_client);
                            menu.connecting = true;
                            menu.notice = "Signing in to RetroAchievements…";
                        } else {
                            stop_achievement_setup();
                            menu.notice = "Enter a valid username and password to sign in.";
                        }
                    } else {
                        achievement_cartridge.reset();
                        menu.notice = "Sign-in canceled.";
                    }
                    // The keyboard consumes controller input. Require a new press after it closes.
                    host.ReadPad();
                    host.previous_buttons = host.pad.buttons;
                }
            }
        } else if (host.paused && options_open && !snapshot_menu && !mapping_row && achievement_shortcut && (pressed & kButtonR3)) {
            achievement_menu.emplace();
            reset_confirmation = false;
        } else
#endif
        if (host.paused && snapshot_menu) {
            auto& menu = *snapshot_menu;
            using namespace Retro::BatterySnapshot;
            const auto point = kSnapshotEntries[menu.selection].point;
            if (pressed & host.menu_back) {
                if (menu.confirmed_snapshot) menu.confirmed_snapshot.reset();
                else snapshot_menu.reset();
            } else if (menu.confirmed_snapshot && (pressed & host.menu_select)) {
                const auto token = std::exchange(menu.confirmed_snapshot, std::nullopt);
                menu.notice = "Verifying the game and save snapshot...";
                if (!host.Present(session, game.name, notice, option_selection, slot, &options,
                                  false, true, false, std::nullopt, snapshot_shortcut, &menu)) break;
                Retro::Session probe(host);
                const auto identity = probe.InspectSnapshotIdentity(api, launch);
                if (identity) {
                    const auto result = Restore(probe.SaveBase(), point, *identity, token);
                    if (result == RestoreResult::restored) menu.available.back() = true;
                    menu.notice = SnapshotRestoreMessage(result);
                } else {
                    menu.notice = probe.Error();
                }
            } else if (!menu.confirmed_snapshot) {
                constexpr unsigned count = kSnapshotEntries.size();
                if (pressed & (kButtonUp | kButtonDown)) {
                    const unsigned step = pressed & kButtonUp ? count - 1 : 1;
                    menu.selection = (menu.selection + step) % count;
                }
                else if ((pressed & host.menu_select) && menu.available[menu.selection]) {
                    menu.notice = "Checking the selected snapshot...";
                    if (!host.Present(session, game.name, notice, option_selection, slot, &options,
                                      false, true, false, std::nullopt, snapshot_shortcut, &menu)) break;
                    menu.confirmed_snapshot = ReadSnapshotToken(session.SaveBase(), point,
                        ScopeDigest(launch.game_key, launch.save_profile_key));
                    menu.notice = menu.confirmed_snapshot ? "" : "This snapshot could not be verified for this game and player.";
                }
            }
        } else if (host.paused && mapping_row) {
            if (pressed & host.menu_back) { mapping_row.reset(); notice.clear(); }
            else if (pressed & host.menu_undo) {
                if (session.SavePlayerOneMapping(std::nullopt)) { host.mapping = host.profile_mapping; notice.clear(); }
                else notice = session.Error();
            } else if (pressed & (kButtonLeft | kButtonRight | host.menu_select)) {
                const int step = pressed & kButtonLeft ? -1 : 1;
                const int next = (host.mapping[*mapping_row] + step + Eden::kPadButtons) % Eden::kPadButtons;
                const auto candidate = Eden::Assign(host.mapping, *mapping_row, next);
                if (session.SavePlayerOneMapping(candidate)) { host.mapping = candidate; notice.clear(); }
                else notice = session.Error();
            } else if (pressed & (kButtonUp | kButtonDown)) {
                const int step = pressed & kButtonUp ? -1 : 1;
                mapping_row = (*mapping_row + Eden::kGameButtons + step) % Eden::kGameButtons;
                notice.clear();
            }
        } else if (host.paused && options_open && snapshot_shortcut && (pressed & host.menu_undo)) {
            snapshot_menu = ReadSnapshotMenu(session.SaveBase());
            reset_confirmation = false;
        } else if (host.paused && options_open && session.HasSystemDefaults() && (pressed & host.menu_mapping)) {
            scope_settings(host.option_scope == Retro::OptionScope::game ? Retro::OptionScope::system : Retro::OptionScope::game);
        } else if (host.paused && options_open) {
            const auto scope = host.option_scope;
            const bool defaults = scope == Retro::OptionScope::system;
            const auto count = static_cast<unsigned>(options.size()) + 2;
            if (pressed & kButtonUp) option_selection = (option_selection + count - 1) % count;
            if (pressed & kButtonDown) option_selection = (option_selection + 1) % count;
            if ((pressed & (kButtonL1 | kButtonR1)) && !options.empty()) {
                const bool backwards = pressed & kButtonL1;
                if (!option_selection || option_selection > options.size()) {
                    option_selection = backwards ? static_cast<unsigned>(options.size()) : 1;
                } else {
                    const auto start = option_selection - 1;
                    const auto& current = options[start].category;
                    for (unsigned step = 1; step <= options.size(); ++step) {
                        const auto index = backwards ? (start + options.size() - step) % options.size() : (start + step) % options.size();
                        if (options[index].category != current) { option_selection = static_cast<unsigned>(index) + 1; break; }
                    }
                }
            }
            if (pressed & (kButtonUp | kButtonDown | kButtonL1 | kButtonR1)) reset_confirmation = false;
            if ((pressed & host.menu_back) || (!option_selection && (pressed & host.menu_select))) {
                if (defaults) scope_settings(Retro::OptionScope::game);
                else {
                    if (settings_only) break;
                    options_open = false; reset_confirmation = false; notice.clear();
                }
            } else if (option_selection == count - 1 && (pressed & host.menu_select)) {
                if (!reset_confirmation) {
                    reset_confirmation = true;
                    notice = defaults ? "Select Reset again to restore the factory values." :
                        session.HasSystemDefaults() ? "Select Reset again to use this system's defaults." :
                        "Select Reset again to save Nightshade defaults for the next launch.";
                } else {
                    notice = session.ResetOptions(scope) ?
                        (defaults ? "Factory defaults saved for next launch." :
                        session.HasSystemDefaults() ? "This game will use system defaults at next launch." :
                        "Nightshade defaults saved for next launch.") : session.Error();
                    options = session.Options(scope); reset_confirmation = false;
                }
            } else if (option_selection && option_selection <= options.size() && (pressed & (kButtonLeft | kButtonRight | host.menu_select))) {
                const auto& option = options[option_selection - 1];
                const auto current = std::find_if(option.values.begin(), option.values.end(), [&](const auto& value) { return value.value == option.next_launch; });
                const auto index = static_cast<std::size_t>(current - option.values.begin());
                const auto next = pressed & kButtonLeft ? (index + option.values.size() - 1) % option.values.size() : (index + 1) % option.values.size();
                notice = session.SaveOption(option.key, option.values[next].value, scope) ?
                    "Saved. This choice takes effect next launch." : session.Error();
                options = session.Options(scope); reset_confirmation = false;
            }
        } else if (!running) {
            if (pressed & kButtonUp) selection = (selection + 2) % 3;
            if (pressed & kButtonDown) selection = (selection + 1) % 3;
            if (pressed & host.menu_back) break;
            if (pressed & host.menu_select) {
                if (selection == 2) break;
                if (selection == 1) {
                    options = session.Options(); option_selection = 0; options_open = true;
                    reset_confirmation = false; notice = session.OptionsWarning();
                } else {
                    running = session.Open(api, launch);
                    launch_problem = running ? std::string{} : session.Error();
                    notice = launch_problem; options = session.Options();
                    if (running) {
                        host.mapping = session.PlayerOneMapping().value_or(host.profile_mapping);
                        selection = 0; host.Pause(false);
                    }
                }
            }
            if (!options_open) notice = launch_problem;
        } else if (host.paused) {
            const bool save_states = host.SupportsSaveStates() && session.AllowsSaveStates();
            const unsigned save_and_return = save_states ? 3 : 1;
            const unsigned count = save_and_return + (game.system == System::fds ? 4 : 2);
            if (pressed & kButtonUp) selection = (selection + count - 1) % count;
            if (pressed & kButtonDown) selection = (selection + 1) % count;
            if (save_states && (pressed & kButtonLeft)) slot = (slot + 9) % 10;
            if (save_states && (pressed & kButtonRight)) slot = (slot + 1) % 10;
            if (pressed & host.menu_back) host.Pause(false);
            if (pressed & host.menu_select) {
                if (selection == 0) host.Pause(false);
                else if (save_states && selection == 1) notice = session.SaveState(slot) ? "State saved." : session.Error();
                else if (save_states && selection == 2) notice = session.LoadState(slot) ? "State restored." : session.Error();
                else if (selection == save_and_return) {
                    if (session.SaveStatus() != Retro::SaveReadiness::unavailable &&
                        !host.Present(session, game.name, {}, selection, slot, nullptr, false, false, true)) break;
                    if (session.SaveRamForExit()) {
                        clean_return = true;
                        exit_saved = session.SaveStatus() == Retro::SaveReadiness::current;
                        (void)session.SaveFrameResume();
#if NIGHTSHADE_ENABLE_ACHIEVEMENTS
                        if (achievement_http) achievement_http->Drain(std::chrono::milliseconds(1500));
#endif
                        break;
                    }
                    notice = session.Error(); // retain the live session so the player can retry
                } else if (selection == count - 1) {
                    options = session.Options(); option_selection = 0; options_open = true;
                    reset_confirmation = false; notice = session.OptionsWarning();
                } else {
                    host.pulse_buttons = 1u << (selection == save_and_return + 1 ?
                        RETRO_DEVICE_ID_JOYPAD_R : RETRO_DEVICE_ID_JOYPAD_L);
                    host.Pause(false);
                }
            } else if (save_states && host.paused && (pressed & host.menu_undo)) {
                notice = session.UndoLoadState() ? "Restored the game from before the last load." : session.Error();
            } else if (host.paused && (pressed & host.menu_mapping) && !session.OptionsFile().empty()) {
                mapping_row = 0;
                notice = session.OptionsWarning();
            }
            if (session.ShutdownRequested()) { host.error = session.Error(); break; }
        } else {
            const auto requested = host.playback_request;
            const auto playback = session.AllowsPlayback(requested) ? requested : Retro::Playback::normal;
            if (host.playback != playback) next_frame = now;
            host.SetPlaybackMode(playback);
            if (!host.error.empty()) break;
            if (playback == Retro::Playback::rewind) {
                if (!session.RewindFrame() && !session.Error().empty()) host.Notification(session.Error());
                if (session.ShutdownRequested()) { host.error = session.Error(); break; }
            } else {
                const auto frames = playback == Retro::Playback::fast_forward ? 2u : 1u;
                bool advanced = true;
                for (unsigned frame = 0; advanced && frame < frames; ++frame) {
                    advanced = session.Run(playback);
                    if (advanced) {
                        host.activity.Frame();
                        host.pulse_buttons = 0;
                    }
                }
                if (!advanced) { if (!session.Error().empty()) host.error = session.Error(); break; }
                if (!history_saved) {
                    history_saved = true;
                    if (!remember()) notice = "Recent game history could not be saved.";
                }
                if (Clock::now() >= autosave) {
                    if (!session.SaveRam()) { notice = session.Error(); host.Pause(true); }
                    autosave = Clock::now() + std::chrono::seconds(30);
                }
            }
        }
        if (running && host.paused) session.IdleAchievements();
        if (!host.Present(session, game.name, notice, options_open ? option_selection : selection,
                          slot, options_open ? &options : nullptr, !running && !settings_only, settings_only,
                          false, mapping_row, snapshot_shortcut, snapshot_menu ? &*snapshot_menu : nullptr,
                          achievement_shortcut, achievement_menu ? &*achievement_menu : nullptr)) break;
        const double intervals = host.playback == Retro::Playback::slow_motion ? 2.0 :
            host.playback == Retro::Playback::rewind ? Retro::kRewindFrameInterval : 1.0;
        const auto period = std::chrono::duration_cast<Clock::duration>(
            std::chrono::duration<double>(intervals / (host.paused ? 60 : session.AV().timing.fps)));
        next_frame += period;
        if (Clock::now() - next_frame > period * 3) next_frame = Clock::now();
        std::this_thread::sleep_until(next_frame);
    }
    host.audio.stop();
    if (running && report) {
        if (const auto content = session.ReportContent()) *report = Compatibility::Draft{game.system, *content};
    }
    std::vector<std::uint8_t> recent_frame;
    if (record_activity && clean_return && !host.hardware_frame && host.texture && host.error.empty()) {
        try {
            recent_frame = RecentFrames::Encode(host.rgba, host.width, host.height, session.AV().geometry.aspect_ratio);
        } catch (const std::bad_alloc&) {
            // The ordinary game save already succeeded and the title can return to the launcher.
        }
    }
    const bool saved = session.Close();
    if (!saved) return session.Error();
    if (record_activity && history_saved && clean_return && host.error.empty()) {
        const auto seconds = std::chrono::duration_cast<std::chrono::seconds>(play_time).count();
        try {
            record_activity(static_cast<unsigned>(std::clamp<std::int64_t>(seconds, 0, std::numeric_limits<unsigned>::max())),
                            exit_saved, recent_frame);
        } catch (const std::bad_alloc&) {
            // Play history and its thumbnail are optional after a complete save and exit.
        }
    }
    return host.error;
}
} // namespace

bool HasNativeFrameResume(System system, std::string_view profile_key, std::string_view game_key) {
    return system != System::psp && system != System::n3ds && system != System::psvita &&
        !profile_key.empty() && NativeCoreIncluded(system) &&
        Retro::FrameResume::Exists(Retro::SaveBaseFor(ProfileDirectory(system, profile_key) + "/saves", game_key));
}

std::optional<NativeSaveTarget> InspectNativeSaveTarget(const Game& game, std::string_view profile_key) {
    const auto& descriptor = Describe(game.system);
    if (descriptor.engine != Engine::libretro || !NativeCoreIncluded(game.system) || game.folder) return {};
    const auto profiles = Eden::Profiles::Read();
    if (Eden::Profiles::IndexOf(profiles, profile_key) < 0) return {};
    Retro::Launch launch;
    launch.game_path = game.path;
    launch.game_key = game.key;
    launch.core_id = descriptor.core;
    launch.save_profile_key = profile_key;
    launch.system_directory = SystemDirectory(game.system) + "/bios";
    launch.save_directory = ProfileDirectory(game.system, profile_key) + "/saves";
    class ProbeHost final : public Retro::Host {
        void Video(const Retro::Frame&) override {}
        void Audio(std::span<const std::int16_t>, double) override {}
        void PollInput() override {}
        std::int16_t Input(unsigned, unsigned, unsigned, unsigned) override { return 0; }
    } host;
    Retro::Session probe(host);
    const auto identity = probe.InspectSnapshotIdentity(CoreApi(launch.core_id), launch);
    if (!identity) return {};
    return NativeSaveTarget{probe.SaveBase(), *identity};
}

std::string ReadNativeSaveBackup(const Game& game, std::string_view profile_key, std::size_t max_bytes) {
    const auto target = InspectNativeSaveTarget(game, profile_key);
    return target ? Retro::BatterySnapshot::ReadLastSaveBackup(target->base, target->identity, max_bytes) : std::string{};
}

std::string RunNativeSession(const std::string& key, bool settings_only, std::optional<Compatibility::Draft>* report,
                             bool resume_frame, const std::string& selected_cover) {
    if (report) report->reset();
    const auto identity = ParseKey(key);
    if (!identity || !NativeCoreIncluded(identity->system)) return "This console's emulator is not included in this build.";
    const auto roots = ReadLibraryRoots(Eden::kDataDir);
    const auto game = Resolve(key, roots.roots);
    if (!game) return roots.error.empty() ?
        "This game's drive or file is unavailable. Reconnect the drive and refresh the Library." : roots.error;
    const auto setup_problem = settings_only ? std::string{} :
        NativeSetupProblem(game->system, Eden::kDataDir, game->path, game->folder);
    if (!setup_problem.empty()) return setup_problem;
    // Never save under a generated-but-unpersisted profile ID.
    const auto profiles = Eden::Profiles::Read();
    const int index = Eden::Profiles::CurrentIndex();
    if (profiles.empty() || index < 0 || index >= static_cast<int>(profiles.size())) return "Choose a saved player profile before opening this game.";
    Retro::Launch launch;
    launch.game_path = game->path; launch.game_key = key;
    launch.core_id = std::string(Describe(game->system).core);
    if (game->system == System::n3ds) {
        const auto root = std::find_if(roots.roots.begin(), roots.roots.end(), [&](const Root& entry) {
            return entry.system == identity->system && entry.id == identity->root;
        });
        if (root == roots.roots.end()) return "The Nintendo 3DS library location is unavailable.";
        launch.homebrew3ds_root = *root;
    }
#ifdef NIGHTSHADE_CORE_MUPEN64PLUS_NEXT_REVISION
    if (launch.core_id == "mupen64plus_next") launch.core_revision = NIGHTSHADE_CORE_MUPEN64PLUS_NEXT_REVISION;
#endif
#ifdef NIGHTSHADE_CORE_MGBA_REVISION
    if (launch.core_id == "mgba") launch.core_revision = NIGHTSHADE_CORE_MGBA_REVISION;
#endif
#ifdef NIGHTSHADE_CORE_FCEUMM_REVISION
    if (launch.core_id == "fceumm") launch.core_revision = NIGHTSHADE_CORE_FCEUMM_REVISION;
#endif
#ifdef NIGHTSHADE_CORE_MESEN_REVISION
    if (launch.core_id == "mesen") launch.core_revision = NIGHTSHADE_CORE_MESEN_REVISION;
#endif
#ifdef NIGHTSHADE_CORE_MESENS_REVISION
    if (launch.core_id == "mesens") launch.core_revision = NIGHTSHADE_CORE_MESENS_REVISION;
#endif
#ifdef NIGHTSHADE_CORE_MELONDSDS_REVISION
    if (launch.core_id == "melondsds") launch.core_revision = NIGHTSHADE_CORE_MELONDSDS_REVISION;
#endif
#ifdef NIGHTSHADE_CORE_BSNES_REVISION
    if (launch.core_id == "bsnes") launch.core_revision = NIGHTSHADE_CORE_BSNES_REVISION;
#endif
#ifdef NIGHTSHADE_CORE_MEDNAFEN_VB_REVISION
    if (launch.core_id == "mednafen_vb") launch.core_revision = NIGHTSHADE_CORE_MEDNAFEN_VB_REVISION;
#endif
#ifdef NIGHTSHADE_CORE_POKEMINI_REVISION
    if (launch.core_id == "pokemini") launch.core_revision = NIGHTSHADE_CORE_POKEMINI_REVISION;
#endif
#ifdef NIGHTSHADE_CORE_SWANSTATION_REVISION
    if (launch.core_id == "swanstation") launch.core_revision = NIGHTSHADE_CORE_SWANSTATION_REVISION;
#endif
#ifdef NIGHTSHADE_CORE_GEARSYSTEM_REVISION
    if (launch.core_id == "gearsystem") launch.core_revision = NIGHTSHADE_CORE_GEARSYSTEM_REVISION;
#endif
#ifdef NIGHTSHADE_CORE_MEDNAFEN_PCE_REVISION
    if (launch.core_id == "mednafen_pce") launch.core_revision = NIGHTSHADE_CORE_MEDNAFEN_PCE_REVISION;
#endif
#ifdef NIGHTSHADE_CORE_GW_REVISION
    if (launch.core_id == "gw") launch.core_revision = NIGHTSHADE_CORE_GW_REVISION;
#endif
#ifdef NIGHTSHADE_CORE_BLASTEM_REVISION
    if (launch.core_id == "blastem") launch.core_revision = NIGHTSHADE_CORE_BLASTEM_REVISION;
#endif
#ifdef NIGHTSHADE_CORE_GEOLITH_REVISION
    if (launch.core_id == "geolith") launch.core_revision = NIGHTSHADE_CORE_GEOLITH_REVISION;
#endif
#ifdef NIGHTSHADE_CORE_MEDNAFEN_SATURN_REVISION
    if (launch.core_id == "mednafen_saturn") launch.core_revision = NIGHTSHADE_CORE_MEDNAFEN_SATURN_REVISION;
#endif
#ifdef NIGHTSHADE_CORE_FLYCAST_REVISION
    if (launch.core_id == "flycast") launch.core_revision = NIGHTSHADE_CORE_FLYCAST_REVISION;
#endif
#ifdef NIGHTSHADE_CORE_PPSSPP_REVISION
    if (launch.core_id == "ppsspp") launch.core_revision = NIGHTSHADE_CORE_PPSSPP_REVISION;
#endif
#ifdef NIGHTSHADE_CORE_AZAHAR_REVISION
    if (launch.core_id == "azahar") launch.core_revision = NIGHTSHADE_CORE_AZAHAR_REVISION;
#endif
#ifdef NIGHTSHADE_CORE_VITA3K_REVISION
    if (launch.core_id == "vita3k") {
        launch.core_revision = NIGHTSHADE_CORE_VITA3K_REVISION;
        launch.options["vita3k_memory_mapping"] = "disabled";
    }
#endif
    launch.system_directory = SystemDirectory(game->system) + "/bios";
    launch.save_profile_key = profiles[static_cast<std::size_t>(index)].Key();
    const auto profile_directory = ProfileDirectory(game->system, launch.save_profile_key);
    launch.save_directory = profile_directory + "/saves";
    launch.settings_directory = profile_directory + "/config";
#if defined(NIGHTSHADE_CORE_MUPEN64PLUS_NEXT_INTERPRETER_ONLY) && NIGHTSHADE_CORE_MUPEN64PLUS_NEXT_INTERPRETER_ONLY
    if (game->system == System::n64)
        launch.options[kN64CpuOption] = kN64CachedInterpreter;
#endif
    if (launch.core_id == "mgba") ApplyMgbaDefaults(game->system, launch);
    if (launch.core_id == "melondsds") {
        launch.options["melonds_number_of_screen_layouts"] = "2";
        launch.options["melonds_screen_layout1"] = "top-bottom";
        launch.options["melonds_screen_layout2"] = "left-right";
        launch.options["melonds_screen_gap"] = "0";
        launch.options["melonds_touch_mode"] = "auto";
    }
    return RunPresentedSession(*game, launch, Eden::AppFile("ui/fonts/montserrat-medium.pefont"),
        Eden::LoadPreferences(), [&] {
            const bool last = Eden::SaveLastGame(key);
            const bool recent = Eden::SaveRecentGame(key);
            return last && recent;
        }, settings_only, report, [&](unsigned seconds, bool saved, std::span<const std::uint8_t> frame) {
            (void)Eden::RecordRecentActivity(key, seconds, saved);
            if (!frame.empty()) {
                (void)RecentFrames::Publish(Eden::ConfigFile("recent-frames"), launch.save_profile_key, key,
                                            Eden::LoadRecentGames(), frame);
            }
        }, resume_frame, selected_cover);
}
} // namespace Nightshade::Systems
