// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "catalog.h"
#include <filesystem>
#include <fstream>

namespace Nightshade::Systems {
#if defined(PS5_NATIVE) && defined(NIGHTSHADE_CORE_MUPEN64PLUS_NEXT) && \
    (!defined(NIGHTSHADE_CORE_MUPEN64PLUS_NEXT_INTERPRETER_ONLY) || \
     !NIGHTSHADE_CORE_MUPEN64PLUS_NEXT_INTERPRETER_ONLY || \
     !defined(NIGHTSHADE_CORE_MUPEN64PLUS_NEXT_REVISION))
#error The native Nintendo 64 core requires an interpreter-only build receipt and revision.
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
#ifdef NIGHTSHADE_CORE_BSNES
    // Satellaview still needs setup and runtime verification.
    if (system == System::snes) return true;
#endif
    (void)system;
    return false;
}
inline std::string NativeSetupProblem(System system, const std::string& data_directory) {
    if (system != System::fds) return {};
    const auto path = std::filesystem::path(data_directory) / "systems/fds/bios/disksys.rom";
    std::error_code error;
    const bool regular = std::filesystem::is_regular_file(std::filesystem::symlink_status(path, error));
    if (error || !regular || std::filesystem::file_size(path, error) != 8192 || error ||
        !std::ifstream(path, std::ios::binary).good())
        return "Famicom Disk System needs a readable 8 KiB disksys.rom in " + path.parent_path().string() + ".";
    return {};
}
// Called only after the launcher has released its display/audio/input resources.
// An empty result means a normal return to the library; otherwise show the reason.
std::string RunNativeSession(const std::string& key, bool settings_only = false);
} // namespace Nightshade::Systems
