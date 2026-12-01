// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "catalog.h"
#include "battery_snapshot.h"
#include "../compatibility_report.h"
#include "native_firmware.h"

namespace Nightshade::Systems {
#if defined(PS5_NATIVE) && defined(NIGHTSHADE_CORE_MUPEN64PLUS_NEXT) && \
    (!defined(NIGHTSHADE_CORE_MUPEN64PLUS_NEXT_INTERPRETER_ONLY) || \
     !NIGHTSHADE_CORE_MUPEN64PLUS_NEXT_INTERPRETER_ONLY || \
     !defined(NIGHTSHADE_CORE_MUPEN64PLUS_NEXT_REVISION))
#error The native Nintendo 64 core requires an interpreter-only build receipt and revision.
#endif
#if defined(PS5_NATIVE) && defined(NIGHTSHADE_CORE_PPSSPP) && \
    (!defined(NIGHTSHADE_CORE_PPSSPP_SOFTWARE_ONLY) || \
     !NIGHTSHADE_CORE_PPSSPP_SOFTWARE_ONLY || !defined(NIGHTSHADE_CORE_PPSSPP_REVISION))
#error The native PSP core requires a software-only SDK build receipt and revision.
#endif
#if defined(PS5_NATIVE) && defined(NIGHTSHADE_CORE_AZAHAR) && \
    (!defined(NIGHTSHADE_CORE_AZAHAR_SOFTWARE_ONLY) || \
     !NIGHTSHADE_CORE_AZAHAR_SOFTWARE_ONLY || !defined(NIGHTSHADE_CORE_AZAHAR_REVISION))
#error The native Nintendo 3DS core requires a software-only SDK build receipt and revision.
#endif
#if defined(NIGHTSHADE_CORE_VITA3K) && \
    (!defined(PS5_NATIVE) || !defined(EDEN_PS5_OPENGL) || \
     !defined(NIGHTSHADE_CORE_VITA3K_REVISION))
#error The native PS Vita core requires a verified interpreter build and the PS5 OpenGL frontend.
#endif

inline bool NativeCoreIncluded(System system) {
#ifdef NIGHTSHADE_CORE_POKEMINI
    if (system == System::pokemini) return true;
#endif
#ifdef NIGHTSHADE_CORE_MEDNAFEN_VB
    if (system == System::virtualboy) return true;
#endif
#ifdef NIGHTSHADE_CORE_MUPEN64PLUS_NEXT
    if (system == System::n64) return true;
#endif
#ifdef NIGHTSHADE_CORE_MELONDSDS
    if (system == System::nds) return true;
#endif
#ifdef NIGHTSHADE_CORE_MGBA
    if (system == System::gb || system == System::gbc || system == System::gba || system == System::sgb) return true;
#endif
#ifdef NIGHTSHADE_CORE_FCEUMM
    if (system == System::nes || system == System::fds) return true;
#endif
#ifdef NIGHTSHADE_CORE_MESEN
    if (system == System::vs) return true;
#endif
#ifdef NIGHTSHADE_CORE_MESENS
    if (system == System::satellaview) return true;
#endif
#ifdef NIGHTSHADE_CORE_BSNES
    if (system == System::snes) return true;
#endif
#ifdef NIGHTSHADE_CORE_SWANSTATION
    if (system == System::ps1) return true;
#endif
#ifdef NIGHTSHADE_CORE_GEARSYSTEM
    if (system == System::mastersystem || system == System::gamegear) return true;
#endif
#ifdef NIGHTSHADE_CORE_MEDNAFEN_PCE
    if (system == System::pcengine) return true;
#endif
#ifdef NIGHTSHADE_CORE_GW
    if (system == System::gamewatch) return true;
#endif
#ifdef NIGHTSHADE_CORE_BLASTEM
    if (system == System::genesis || system == System::segacd) return true;
#endif
#ifdef NIGHTSHADE_CORE_GEOLITH
    if (system == System::neogeo) return true;
#endif
#ifdef NIGHTSHADE_CORE_MEDNAFEN_SATURN
    if (system == System::saturn) return true;
#endif
#ifdef NIGHTSHADE_CORE_FLYCAST
    if (system == System::dreamcast) return true;
#endif
#ifdef NIGHTSHADE_CORE_PPSSPP
    if (system == System::psp) return true;
#endif
#ifdef NIGHTSHADE_CORE_AZAHAR
    if (system == System::n3ds) return true;
#endif
#ifdef NIGHTSHADE_CORE_VITA3K
    if (system == System::psvita) return true;
#endif
    (void)system;
    return false;
}
inline std::string_view NativeMediaProblem(System system, std::string_view game_path, bool folder = false) {
    if (system == System::saturn && !game_path.empty() && !IsCdImageExtension(NativeMediaExtension(game_path)))
        return kSaturnMediaProblem;
    if (system == System::dreamcast && !game_path.empty() && NativeMediaExtension(game_path) != ".elf")
        return kDreamcastMediaProblem;
    if (system == System::psp && !game_path.empty() && !IsPspHomebrewExtension(NativeMediaExtension(game_path)))
        return kPspMediaProblem;
    if (system == System::n3ds && !game_path.empty() && NativeMediaExtension(game_path) != ".3dsx")
        return kHomebrew3dsMediaProblem;
    if (system == System::psvita && !folder && !game_path.empty() && NativeMediaExtension(game_path) != ".vpk")
        return kVitaMediaProblem;
    return {};
}
inline std::string NativeSetupProblem(System system, const std::string& data_directory,
                                      std::string_view game_path = {}, bool folder = false) {
    if (const auto problem = NativeMediaProblem(system, game_path, folder); !problem.empty()) return std::string(problem);
    return NativeFirmwareProblem(system, data_directory, game_path);
}
bool HasNativeFrameResume(System system, std::string_view profile_key, std::string_view game_key);
struct NativeSaveTarget {
    std::string base;
    Retro::BatterySnapshot::Identity identity;
};
std::optional<NativeSaveTarget> InspectNativeSaveTarget(const Game& game, std::string_view profile_key);
std::string ReadNativeSaveBackup(const Game& game, std::string_view profile_key, std::size_t max_bytes);

// Called only after the launcher has released its display/audio/input resources.
// An empty result means a normal return to the library; otherwise show the reason.
std::string RunNativeSession(const std::string& key, bool settings_only = false,
                             std::optional<Compatibility::Draft>* report = nullptr,
                             bool resume_frame = false, const std::string& selected_cover = {});
} // namespace Nightshade::Systems
