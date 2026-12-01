// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "catalog.h"
#include <array>
#include <cerrno>
#include <fcntl.h>
#include <filesystem>
#include <sys/stat.h>
#include <unistd.h>

namespace Nightshade::Systems {
namespace Firmware {

inline bool ReadAt(int file, std::uint8_t* bytes, std::size_t size, off_t offset) {
    while (size > 0) {
        const auto count = ::pread(file, bytes, size, offset);
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) return false;
        bytes += count;
        size -= static_cast<std::size_t>(count);
        offset += count;
    }
    return true;
}

inline bool BsxHeader(int file, off_t bank) {
    std::array<std::uint8_t, 64> header{};
    if (!ReadAt(file, header.data(), header.size(), bank + 0x7fc0) || header[0x16] != 0xe5)
        return false;
    const auto map_mode = header[0x15] & ~0x10;
    const bool correct_map = bank == 0 ? map_mode == 0x20 || map_mode == 0x22 : map_mode == 0x21 || map_mode == 0x25;
    if (!correct_map) return false;
    const unsigned reset = header[0x3c] | (unsigned{header[0x3d]} << 8);
    std::uint8_t opcode = 0;
    return reset >= 0x8000 && ReadAt(file, &opcode, 1, bank + (reset & 0x7fff)) &&
           opcode != 0x00 && opcode != 0xff && opcode != 0xcc;
}

inline bool Check(const std::filesystem::path& path, off_t expected_size, bool bsx) {
    const int file = ::open(path.c_str(), O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
    if (file < 0) return false;
    struct stat status{};
    std::uint8_t first = 0;
    const bool valid = ::fstat(file, &status) == 0 && S_ISREG(status.st_mode) && status.st_size == expected_size &&
        (bsx ? BsxHeader(file, 0) || BsxHeader(file, 0x8000) : ReadAt(file, &first, 1, 0));
    (void)::close(file);
    return valid;
}

template <std::size_t Count>
bool CheckAny(const std::filesystem::path& directory, const std::array<std::string_view, Count>& names, off_t size) {
    std::error_code error;
    if (!std::filesystem::is_directory(std::filesystem::symlink_status(directory, error)) || error) return false;
    for (const auto name : names) if (Check(directory / name, size, false)) return true;
    return false;
}
} // namespace Firmware

inline std::string BsxFirmwareProblemInDirectory(const std::filesystem::path& directory) {
    return Firmware::Check(directory / "BS-X.bin", 1u << 20, true) ? std::string{} :
        "Satellaview memory packs need a readable 1 MiB BS-X.bin with a Satellaview cartridge header in " +
        directory.string() + ".";
}

inline constexpr std::string_view kPceSystemCard = "syscard3.pce";
inline constexpr std::size_t kPceSystemCardSize = 256 * 1024;
inline constexpr std::size_t kSegaCdBiosSize = 128 * 1024;
inline constexpr std::array<std::string_view, 3> kSegaCdBiosNames{
    "bios_CD_U.bin", "bios_CD_E.bin", "bios_CD_J.bin"};
inline constexpr off_t kSaturnBiosSize = 512u << 10;
inline constexpr std::array<std::string_view, 2> kSaturnBiosNames{"mpr-17933.bin", "sega_101.bin"};
inline constexpr std::size_t kSaturnBackupRamSize = 32u << 10;
inline constexpr std::string_view kSaturnMediaProblem = "Choose a Sega Saturn CUE or CHD file.";
inline constexpr std::string_view kDreamcastMediaProblem = "This Dreamcast test engine opens homebrew ELF files. Disc images are still planned.";
inline constexpr std::string_view kPspMediaProblem = "This PSP test engine opens user-mode homebrew ELF files and plaintext homebrew PBP packages.";
inline constexpr std::string_view kPspPbpProblem = "Choose a bootable PSP homebrew package with an unencrypted ELF and no disc data.";
inline bool IsPspHomebrewExtension(std::string_view extension) {
    return extension == ".elf" || extension == ".pbp";
}
inline constexpr std::string_view kHomebrew3dsMediaProblem = "Choose a self-contained Nintendo 3DS homebrew file (.3dsx).";
inline constexpr std::string_view kVitaMediaProblem = "Choose a PlayStation Vita homebrew VPK or unpacked application folder.";
inline constexpr std::string_view kNeoGeoAesBios = "aes.zip";
inline constexpr std::size_t kNeoGeoAesBiosLimit = 8u << 20;
inline constexpr std::size_t kNeoGeoFirmwareSize = 256u << 10; // selected BIOS and zoom ROM
inline constexpr std::size_t kNeoGeoCardSize = 2048;

inline constexpr bool IsCdImageExtension(std::string_view extension) {
    return extension == ".cue" || extension == ".chd";
}

inline std::string NativeMediaExtension(std::string_view path) {
    auto extension = std::filesystem::path(path).extension().string();
    for (auto& letter : extension) if (letter >= 'A' && letter <= 'Z') letter += 'a' - 'A';
    return extension;
}

inline std::string PceCdFirmwareProblemInDirectory(const std::filesystem::path& directory) {
    std::error_code error;
    if (std::filesystem::is_directory(std::filesystem::symlink_status(directory, error)) && !error &&
        Firmware::Check(directory / kPceSystemCard, kPceSystemCardSize, false)) return {};
    return "PC Engine CD games need a readable 256 KiB syscard3.pce in " + directory.string() + ".";
}

inline std::string SegaCdFirmwareProblemInDirectory(const std::filesystem::path& directory) {
    if (Firmware::CheckAny(directory, kSegaCdBiosNames, kSegaCdBiosSize)) return {};
    return "Sega CD games need a readable 128 KiB BIOS for the disc's region in " + directory.string() +
        ". Use bios_CD_U.bin for North America, bios_CD_E.bin for Europe, or bios_CD_J.bin for Japan.";
}

inline std::string SaturnFirmwareProblemInDirectory(const std::filesystem::path& directory) {
    if (Firmware::CheckAny(directory, kSaturnBiosNames, kSaturnBiosSize)) return {};
    return "Sega Saturn games need a readable 512 KiB BIOS for the disc's region in " +
        directory.string() + ". Use sega_101.bin for Japan or NTSC Asia and mpr-17933.bin for other regions.";
}

inline std::string NeoGeoFirmwareProblemInDirectory(const std::filesystem::path& directory) {
    std::error_code error;
    if (std::filesystem::is_directory(std::filesystem::symlink_status(directory, error)) && !error) {
        const auto path = directory / kNeoGeoAesBios;
        const int file = ::open(path.c_str(), O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
        if (file >= 0) {
            struct stat status{};
            std::array<std::uint8_t, 4> signature{};
            const bool valid = ::fstat(file, &status) == 0 && S_ISREG(status.st_mode) && status.st_size >= 22 &&
                static_cast<std::uintmax_t>(status.st_size) <= kNeoGeoAesBiosLimit &&
                Firmware::ReadAt(file, signature.data(), signature.size(), 0) &&
                signature == std::array<std::uint8_t, 4>{'P', 'K', 3, 4};
            (void)::close(file);
            if (valid) return {};
        }
    }
    return "Neo Geo AES games need a readable aes.zip in " + directory.string() + ".";
}

inline bool NativeFirmwareRequired(System system, std::string_view game_path = {}) {
    if (system == System::fds || system == System::segacd || system == System::neogeo || system == System::saturn) return true;
    if (system != System::satellaview && system != System::pcengine) return false;
    if (game_path.empty()) return true;
    const auto extension = NativeMediaExtension(game_path);
    // Satellaview archives are checked after selecting a member.
    return system == System::satellaview ? extension == ".bs" : IsCdImageExtension(extension);
}

inline std::string NativeFirmwareProblem(System system, const std::string& data_directory,
                                         std::string_view game_path = {}) {
    if (!NativeFirmwareRequired(system, game_path)) return {};
    const std::filesystem::path data(data_directory);
    if (system == System::fds) {
        const auto directory = data / "systems/fds/bios";
        if (!Firmware::Check(directory / "disksys.rom", 8192, false))
            return "Famicom Disk System needs a readable 8 KiB disksys.rom in " + directory.string() + ".";
    }
    if (system == System::satellaview) return BsxFirmwareProblemInDirectory(data / "systems/satellaview/bios");
    if (system == System::pcengine) return PceCdFirmwareProblemInDirectory(data / "systems/pcengine/bios");
    if (system == System::segacd) return SegaCdFirmwareProblemInDirectory(data / "systems/segacd/bios");
    if (system == System::saturn) return SaturnFirmwareProblemInDirectory(data / "systems/saturn/bios");
    if (system == System::neogeo) return NeoGeoFirmwareProblemInDirectory(data / "systems/neogeo/bios");
    return {};
}
} // namespace Nightshade::Systems
