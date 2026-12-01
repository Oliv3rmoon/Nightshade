// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#include "retro_session.h"
#include "battery_restore.h"
#include "../settings_store.h"
#include "ds_prelaunch_options.h"
#include "native_firmware.h"
#include "disc_media.h"
#include "catalog.h"
#include "directory_fd.h"
#include "homebrew_dol.h"
#include "homebrew_ps2.h"
#include "homebrew_psp.h"
#include "homebrew_vita.h"
#include "homebrew_vita_folder.h"
#include "homebrew_wiiu.h"
#include "rom_archive.h"
#include "../update_check/self_update_sha256.h"
#include <nlohmann/json.hpp>
#if NIGHTSHADE_ENABLE_ACHIEVEMENTS
#include <rc_consoles.h>
#endif

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <memory>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

namespace Nightshade::Retro {
namespace {
constexpr std::size_t kMaxRom = 128u << 20, kMaxState = 64u << 20;
constexpr std::size_t kMaxRewindBytes = 16u << 20;
constexpr std::size_t kMaxRewindPart = 1u << 20;
constexpr std::size_t kMaxRewindPoints = 90; // Six seconds at 60 Hz, subject to the byte limit.
// NSSTATE1 contains one core length and its payload checksum. NSSTATE2 also
// includes a progress length, and its checksum binds the header and both parts.
constexpr std::size_t kStateHeader = 112, kStateProgressHeader = 120;
constexpr std::size_t kStateIdentityEnd = 72;
constexpr std::size_t kMaxProgressSection = Achievements::Session::kMaxProgressSection;
constexpr std::array<unsigned, BatterySnapshot::kCollectionIndex> kBatteryMemory{
    RETRO_MEMORY_SAVE_RAM, RETRO_MEMORY_RTC};
constexpr auto kMaxArchive = Systems::kMaxRomArchiveBytes;
constexpr std::size_t kBlastEmMaxCartridge = (16u << 20) + 512; // includes a possible SMD copier header
constexpr unsigned kLoadedFirmwareMemory = 0x10000; // original firmware selected by the pinned core
constexpr unsigned kLoadedFirmwareDigest = 0x10001; // SHA-256 from the Saturn core's actual BIOS load
using Digest = std::array<std::uint8_t, 32>;
Digest Hash(const void* bytes, std::size_t size) {
    self_update_sha256 hash;
    self_update_sha256_start(&hash);
    self_update_sha256_add(&hash, bytes, size);
    Digest result;
    self_update_sha256_finish(&hash, result.data());
    return result;
}
Digest StateChecksum(std::span<const std::uint8_t> bytes, std::size_t header) {
    if (header == kStateHeader) return Hash(bytes.data() + header, bytes.size() - header);
    self_update_sha256 hash;
    self_update_sha256_start(&hash);
    self_update_sha256_add(&hash, bytes.data(), header - Digest{}.size());
    self_update_sha256_add(&hash, bytes.data() + header, bytes.size() - header);
    Digest result;
    self_update_sha256_finish(&hash, result.data());
    return result;
}
void EncodeStateSize(std::uint8_t* bytes, std::uint64_t size) {
    for (unsigned i = 0; i < 8; ++i) bytes[i] = (size >> (i * 8)) & 255;
}
std::uint64_t DecodeStateSize(const std::uint8_t* bytes) {
    std::uint64_t size = 0;
    for (unsigned i = 0; i < 8; ++i) size |= static_cast<std::uint64_t>(bytes[i]) << (i * 8);
    return size;
}
Digest CombineDigest(const Digest& content, const Digest& firmware) {
    std::array<std::uint8_t, 64> bytes;
    std::copy(content.begin(), content.end(), bytes.begin());
    std::copy(firmware.begin(), firmware.end(), bytes.begin() + content.size());
    return Hash(bytes.data(), bytes.size());
}
std::string Hex(const Digest& digest) {
    char text[65];
    self_update_sha256_hex(digest.data(), text);
    return text;
}
bool ReadContents(FILE* file, std::size_t limit, std::vector<std::uint8_t>& data) {
    std::uint8_t buffer[16384];
    for (std::size_t n; (n = std::fread(buffer, 1, sizeof(buffer), file)) != 0;) {
        if (n > limit - data.size()) return false;
        data.insert(data.end(), buffer, buffer + n);
    }
    return !std::ferror(file);
}
// A capped whole-file read. Missing and malformed saves are deliberately different.
bool Read(const std::string& path, std::size_t limit, std::vector<std::uint8_t>& data, bool missing_ok = false) {
    data.clear();
    FILE* file = std::fopen(path.c_str(), "rb");
    if (!file) return missing_ok && errno == ENOENT;
    const bool ok = ReadContents(file, limit, data);
    std::fclose(file);
    return ok;
}
bool ReadGameFile(const std::string& path, std::size_t limit, std::vector<std::uint8_t>& bytes) {
    // Recheck the file opened at launch, even if the drive changed after the scan.
    const int fd = ::open(path.c_str(), O_RDONLY | O_NOFOLLOW | O_NONBLOCK);
    if (fd < 0) return false;
    struct stat st{};
    const auto valid = ::fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && st.st_size > 0 &&
                       static_cast<std::uintmax_t>(st.st_size) <= limit;
    FILE* stream = valid ? ::fdopen(fd, "rb") : nullptr;
    if (!stream) { ::close(fd); return false; }
    const auto close_stream = [](FILE* value) { std::fclose(value); };
    const std::unique_ptr<FILE, decltype(close_stream)> file(stream, close_stream);
    bytes.reserve(static_cast<std::size_t>(st.st_size));
    return ReadContents(file.get(), limit, bytes) && !bytes.empty();
}
// The Wii U diagnostic uses the TV display at 720p. The core advertises
// additional space for larger graphic packs and dual-screen layouts.
void LimitWiiuDiagnosticOutput(retro_system_av_info& av) {
    av.geometry.max_width = std::min(av.geometry.max_width, 1920u);
    av.geometry.max_height = std::min(av.geometry.max_height, 1080u);
}
void LimitPlayDiagnosticOutput(retro_system_av_info& av) {
    av.geometry.max_width = std::min(av.geometry.max_width, 640u);
    av.geometry.max_height = std::min(av.geometry.max_height, 448u);
}
bool RunsWithoutGameSaves(std::string_view core) {
    return core == "ppsspp" || core == "azahar" || core == "vita3k" || core == "cemu" || core == "dolphin" ||
           core == "play";
}
std::string CreateHomebrewWorkDirectory(const std::string& profile, std::string_view prefix) {
    namespace fs = std::filesystem;
    int failure = 0;
    struct Directory {
        int fd;
        ~Directory() { if (fd >= 0) ::close(fd); }
    } parent{Systems::OpenDirectoryNoLinks(profile, failure,
        Systems::DirectoryRootAliases::darwin_temporary, Systems::DirectoryCreation::missing)};
    if (parent.fd < 0) return {};
    std::error_code error;
    const auto base = fs::canonical(profile, error);
    if (error) return {};
    const auto unique = std::chrono::steady_clock::now().time_since_epoch().count();
    for (unsigned attempt = 0; attempt < 32; ++attempt) {
        const auto name = std::string(prefix) + std::to_string(unique) + "-" + std::to_string(attempt);
        const auto path = (base / name).string();
        if (::mkdirat(parent.fd, name.c_str(), 0700) == 0) return path;
        if (errno != EEXIST) return {};
    }
    return {};
}
std::string LowerExtension(const std::filesystem::path& path) {
    auto extension = path.extension().string();
    for (char& c : extension) if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    return extension;
}
bool MatchesExtension(std::string_view list, std::string_view extension) {
    while (!list.empty()) {
        const auto delimiter = list.find('|');
        if (list.substr(0, delimiter) == extension) return true;
        if (delimiter == list.npos) break;
        list.remove_prefix(delimiter + 1);
    }
    return false;
}
bool WriteAt(int directory, const std::string& path, std::span<const std::uint8_t> data) {
    // Exclusive staging avoids following a stale/symlink temporary file. A failed save
    // leaves the previous one intact; a successful rename commits a complete synced file.
    const std::string temporary = path + ".pending";
    const int fd = ::openat(directory, temporary.c_str(), O_CREAT | O_EXCL | O_WRONLY | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd < 0) return false;
    bool ok = true;
    for (std::size_t at = 0; at < data.size();) {
        const auto written = ::write(fd, data.data() + at, data.size() - at);
        if (written < 0 && errno == EINTR) continue;
        if (written <= 0) { ok = false; break; }
        at += static_cast<std::size_t>(written);
    }
    if (ok && ::fsync(fd) != 0) ok = false;
    if (::close(fd) != 0) ok = false;
    if (ok && ::renameat(directory, temporary.c_str(), directory, path.c_str()) != 0) ok = false;
    if (!ok) ::unlinkat(directory, temporary.c_str(), 0);
    return ok;
}
bool Write(const std::string& path, std::span<const std::uint8_t> data) {
    return WriteAt(AT_FDCWD, path, data);
}
bool Contains(const CoreOption& option, const std::string& value) {
    return std::any_of(option.values.begin(), option.values.end(), [&](const auto& item) { return item.value == value; });
}
constexpr char kPictureScaleOption[] = "nightshade_picture_scale";
constexpr char kScreenFilterOption[] = "nightshade_screen_filter";
constexpr char kTimeControlsOption[] = "nightshade_time_controls";
constexpr char kFitScaling[] = "fit";
constexpr char kIntegerScaling[] = "integer";
const CoreOption& PictureOption() {
    static const CoreOption option{kPictureScaleOption, "Picture scaling",
        "Fit preserves the game's display aspect. Integer uses whole source pixels and falls back to Fit when the frame is too large.",
        "Nightshade picture", kFitScaling, kFitScaling, kFitScaling, {{kFitScaling, "Fit"}, {kIntegerScaling, "Integer"}}};
    return option;
}
const CoreOption& ScreenFilterOption() {
    static const CoreOption option{kScreenFilterOption, "Screen filter",
        "Add CRT scanlines or a handheld LCD pixel grid. Both fade when the screen is too small to show the pattern.",
        "Nightshade picture", "off", "off", "off", {{"off", "Off"}, {"crt", "CRT scanlines"}, {"lcd", "LCD grid"}}};
    return option;
}
const CoreOption& TimeControlsOption() {
    static const CoreOption option{kTimeControlsOption, "Held playback controls",
        "Hold the touchpad with R2 for 2x fast-forward, L2 for half speed, or D-pad Left to rewind recent frames. "
        "Hardcore allows only fast-forward. Audio is muted while changing speed.",
        "Nightshade controls", "off", "off", "off", {{"off", "Off"}, {"on", "On"}}};
    return option;
}
using OptionValues = std::map<std::string, std::string>;
std::optional<OptionValues> DecodeOptionValues(const nlohmann::json& document) {
    const auto values = document.find("values");
    if (values == document.end() || !values->is_object() || values->size() > 256) return {};
    OptionValues result;
    for (const auto& [key, value] : values->items()) {
        if (key.empty() || key.size() > 128 || !value.is_string() || value.get_ref<const std::string&>().size() > 4096)
            return {};
        result.emplace(key, value.get<std::string>());
    }
    return result;
}
struct OptionsDirectory {
    int error = 0;
    int fd;
    OptionsDirectory(const std::string& path, Systems::DirectoryCreation create)
        : fd(Systems::OpenDirectoryNoLinks(path, error, Systems::DirectoryRootAliases::darwin_temporary, create)) {}
    ~OptionsDirectory() { if (fd >= 0) ::close(fd); }
};
constexpr char kRepairMappingBeforeWrite[] = "Repair Button mapping in the pause menu before changing the other game settings.";
std::string Text(const char* text, std::size_t limit = 4096) {
    if (!text) return {};
    const auto size = strnlen(text, limit + 1);
    return size > limit ? std::string{} : std::string(text, size);
}
template<typename Definition>
CoreOption DescribeOption(const Definition& definition) {
    CoreOption option;
    option.key = Text(definition.key, 128); option.label = Text(definition.desc, 512);
    option.description = Text(definition.info); option.default_value = Text(definition.default_value);
    for (unsigned i = 0; i < RETRO_NUM_CORE_OPTION_VALUES_MAX && definition.values[i].value; ++i) {
        auto value = Text(definition.values[i].value), label = Text(definition.values[i].label, 512);
        if (!value.empty()) option.values.push_back({value, label.empty() ? value : label});
    }
    return option;
}
} // namespace

std::string SaveBaseFor(const std::string& directory, std::string_view game_key) {
    return directory + "/" + Hex(Hash(game_key.data(), game_key.size()));
}

std::atomic<Session*> Session::active_{nullptr};
bool Api::Complete() const {
    return api_version && init && deinit && set_environment && set_video_refresh && set_audio_sample &&
        set_audio_sample_batch && set_input_poll && set_input_state && get_system_info && get_system_av_info &&
        set_controller_port_device && load_game && unload_game && run && reset && serialize_size && serialize &&
        unserialize && get_memory_data && get_memory_size;
}
Session::~Session() { Close(); }
bool Session::Fail(const std::string& message) { error_ = message; host_.Message(message); return false; }
bool Session::ValidAV(const retro_system_av_info& av) const {
    return av.geometry.base_width && av.geometry.base_height && av.geometry.base_width <= 4096 &&
        av.geometry.base_height <= 4096 && av.geometry.max_width >= av.geometry.base_width &&
        av.geometry.max_height >= av.geometry.base_height && av.geometry.max_width <= 4096 && av.geometry.max_height <= 4096 &&
        std::isfinite(av.geometry.aspect_ratio) && av.geometry.aspect_ratio >= 0 &&
        std::isfinite(av.timing.fps) && av.timing.fps >= 10 && av.timing.fps <= 240 &&
        std::isfinite(av.timing.sample_rate) && av.timing.sample_rate >= 8000 && av.timing.sample_rate <= 384000;
}
bool Session::Open(const Api& api, const Launch& launch, const AchievementLaunch* achievements) {
    return OpenGame(api, launch, achievements, PrepareMode::play);
}
bool Session::OpenForContinue(const Api& api, const Launch& launch, const AchievementLaunch* achievements) {
    return OpenGame(api, launch, achievements, PrepareMode::continue_game);
}
bool Session::OpenGame(const Api& api, const Launch& launch, const AchievementLaunch* achievements, PrepareMode mode) {
    const bool resume = mode == PrepareMode::continue_game;
    if (resume && (launch.save_profile_key.empty() || api.exit_save_ram))
        return Fail("Frame resume is unavailable for this game or player profile.");
    if (achievements) {
#if NIGHTSHADE_ENABLE_ACHIEVEMENTS
        if (resume && achievements->mode == Achievements::Mode::hardcore)
            return Fail("Hardcore mode disables frame resume.");
        if (!Achievements::SupportsConsole(achievements->console) || launch.save_profile_key.empty() ||
            achievements->set_revision == Digest{})
            return Fail("Achievements require a supported console, a saved player profile, and a known achievement set.");
#else
        return Fail("Achievements are unavailable in this build.");
#endif
    }
    return Prepare(api, launch, mode, achievements);
}
bool Session::InspectOptions(const Api& api, const Launch& launch) {
    return Prepare(api, launch, PrepareMode::options);
}
unsigned AchievementConsole(Systems::System system) {
#if NIGHTSHADE_ENABLE_ACHIEVEMENTS
    switch (system) {
    case Systems::System::nes: return RC_CONSOLE_NINTENDO;
    case Systems::System::snes: return RC_CONSOLE_SUPER_NINTENDO;
    case Systems::System::gb: return RC_CONSOLE_GAMEBOY;
    case Systems::System::gbc: return RC_CONSOLE_GAMEBOY_COLOR;
    case Systems::System::gba: return RC_CONSOLE_GAMEBOY_ADVANCE;
    default: break;
    }
#else
    (void)system;
#endif
    return 0;
}
std::optional<BatterySnapshot::Identity> Session::InspectSnapshotIdentity(const Api& api, const Launch& launch) {
    if (!Prepare(api, launch, PrepareMode::snapshot_identity)) return {};
    return SnapshotIdentity();
}
std::optional<AchievementCartridge> Session::InspectAchievementCartridge(const Api& api, const Launch& launch) {
    const auto key = Systems::ParseKey(launch.game_key);
    AchievementCartridge prepared;
    if (key) prepared.console = AchievementConsole(key->system);
    if (!prepared.console) {
        Fail("Achievements are unavailable for this game's system.");
        return {};
    }
    if (!Prepare(api, launch, PrepareMode::snapshot_identity, nullptr, &prepared)) return {};
    return prepared;
}
BatterySnapshot::Identity Session::SnapshotIdentity() const {
    return {game_digest_, BatterySnapshot::ScopeDigest(launch_.game_key, launch_.save_profile_key)};
}
bool Session::Prepare(const Api& api, const Launch& launch, PrepareMode mode,
                      [[maybe_unused]] const AchievementLaunch* achievements,
                      [[maybe_unused]] AchievementCartridge* cartridge) {
    if (initialized_ || loaded_) return Fail("A game is already running in this session.");
    const bool resume = mode == PrepareMode::continue_game;
    const bool load_game = mode == PrepareMode::play || resume;
    const bool inspect_options = mode == PrepareMode::options;
    const bool inspect_identity = mode == PrepareMode::snapshot_identity;
    const auto identity = Systems::ParseKey(launch.game_key);
    const auto system = identity ? identity->system : Systems::System::switch1;
    const bool blastem = launch.core_id == "blastem";
    const bool sega_cd = blastem && system == Systems::System::segacd;
    const bool neogeo = launch.core_id == "geolith";
    const bool saturn = launch.core_id == "mednafen_saturn";
    const bool dreamcast = launch.core_id == "flycast";
    const bool psp = launch.core_id == "ppsspp";
    const bool homebrew3ds = launch.core_id == "azahar";
    const bool homebrew_vita = launch.core_id == "vita3k";
    std::error_code vita_folder_error;
    const bool vita_folder = homebrew_vita &&
        std::filesystem::is_directory(std::filesystem::symlink_status(launch.game_path, vita_folder_error));
    const bool homebrew_wiiu = launch.core_id == "cemu";
    const bool homebrew_dol = launch.core_id == "dolphin";
    const bool homebrew_ps2 = launch.core_id == "play";
    const bool staged_homebrew = homebrew_vita || homebrew_wiiu || homebrew_dol || homebrew_ps2;
    const auto core_extension = homebrew_vita ? "vpk" : homebrew_wiiu ? "rpx" : homebrew_ps2 ? "elf" : "dol";
    const bool transient_homebrew = homebrew3ds || staged_homebrew;
    const bool without_game_saves = RunsWithoutGameSaves(launch.core_id);
    if (without_game_saves && resume) return Fail("Frame resume is unavailable in this homebrew adapter.");
    if (homebrew3ds && (system != Systems::System::n3ds ||
                       LowerExtension(std::filesystem::path(launch.game_path)) != ".3dsx"))
        return Fail(std::string(Systems::kHomebrew3dsMediaProblem));
    if (homebrew_vita && (system != Systems::System::psvita ||
                         (!vita_folder && LowerExtension(std::filesystem::path(launch.game_path)) != ".vpk")))
        return Fail(std::string(Systems::kVitaMediaProblem));
    const auto wiiu_extension = homebrew_wiiu ? LowerExtension(launch.game_path) : std::string{};
    const bool wiiu_bundle = wiiu_extension == ".wuhb";
    if (homebrew_wiiu && (system != Systems::System::wiiu || (!wiiu_bundle && wiiu_extension != ".rpx")))
        return Fail("Choose a Wii U diagnostic RPX program or WUHB bundle.");
    if (homebrew_dol && ((system != Systems::System::gamecube && system != Systems::System::wii) ||
                          LowerExtension(std::filesystem::path(launch.game_path)) != ".dol"))
        return Fail("Choose a GameCube or Wii diagnostic DOL program from its own Library.");
    if (homebrew_ps2) {
#if defined(NIGHTSHADE_PLAY_HOST_CHECK) && defined(__APPLE__) && defined(__aarch64__) && !defined(PS5_NATIVE)
        // Stock Play! uses Foundation's Documents path instead of the libretro save directory.
        const auto* home = std::getenv("HOME");
        const auto* foundation_home = std::getenv("CFFIXED_USER_HOME");
        if (!home || !*home || !foundation_home || std::strcmp(home, foundation_home) != 0)
            return Fail("Start the PlayStation 2 check with its disposable home directory.");
        if (system != Systems::System::ps2 || LowerExtension(launch.game_path) != ".elf")
            return Fail("Choose a PlayStation 2 homebrew ELF from its own Library.");
#else
        return Fail("The Play! diagnostic is available through the macOS arm64 host check.");
#endif
    }
    const bool probe_firmware = inspect_identity && (sega_cd || neogeo || saturn);
    if (without_game_saves && inspect_identity) return Fail("Save snapshots are unavailable in this homebrew adapter.");
    if (inspect_identity && (launch.save_profile_key.empty() || !identity ||
        Systems::Describe(system).engine != Systems::Engine::libretro ||
        Systems::Describe(system).core != launch.core_id ||
        !Systems::Accepts(system, std::filesystem::path(launch.game_path).filename().string())))
        return Fail("Choose a supported classic game and saved player profile to verify its snapshot.");
    if (!inspect_identity || probe_firmware) {
        if (!api.Complete() || api.api_version() != RETRO_API_VERSION)
            return Fail("The emulator has an unsupported core API.");
        if (launch.core_id == "bsnes" && !api.save_files) return Fail("The SNES core is missing its protected save interface.");
        if (launch.core_id == "mesens" && !api.save_files) return Fail("The Satellaview core is missing its protected save interface.");
        if (launch.core_id == "pokemini" && !api.exit_save_ram) return Fail("The Pokemon Mini core is missing its save interface.");
        if (psp && (api.save_files || api.exit_save_ram)) return Fail("The PSP homebrew core must run without a game save interface.");
        if (transient_homebrew && (api.save_files || api.exit_save_ram))
            return Fail("This homebrew core reported unsupported save interfaces.");
        if (probe_firmware && api.save_files)
            return Fail("This emulator does not provide a read-only firmware identity check.");
    }
    if (!Systems::ValidRootId(launch.core_id) || (!inspect_identity && launch.core_revision.empty()) ||
        launch.game_key.empty() || launch.save_directory.empty() ||
        (!transient_homebrew && launch.system_directory.empty()))
        return Fail("The emulator's game, save or BIOS configuration is incomplete.");
    Session* empty = nullptr;
    if (!active_.compare_exchange_strong(empty, this)) return Fail("Another emulator session is still running.");
    api_ = api;
    launch_ = launch;
    report_content_.reset();
    exit_battery_.reset();
    inspecting_identity_ = inspect_identity;
    joypad_ports_ = JoypadPorts(launch.core_id, system);
    error_.clear(); core_error_.clear(); options_.clear(); shutdown_ = false; variables_changed_ = false;
    option_order_.clear(); saved_options_.clear(); options_file_.clear(); options_warning_.clear();
    system_options_.clear(); system_options_name_.clear(); system_options_id_.clear(); system_options_warning_.clear();
    player_one_mapping_.reset();
    player_one_mapping_warning_.clear();
    integer_scaling_ = false;
    screen_filter_ = ScreenFilter::off;
    using Systems::System;
    time_controls_supported_ =
        (launch.core_id == "fceumm" && (system == System::nes || system == System::fds)) ||
        (launch.core_id == "mgba" && (system == System::gb || system == System::gbc || system == System::gba)) ||
        (launch.core_id == "bsnes" && system == System::snes) ||
        (launch.core_id == "pokemini" && system == System::pokemini) ||
        (launch.core_id == "gearsystem" && (system == System::mastersystem || system == System::gamegear)) ||
        (launch.core_id == "blastem" && system == System::genesis);
    time_controls_ = rewind_failed_ = false;
    playback_ = Playback::normal;
    ClearRewindHistory();
    update_option_display_ = nullptr; updating_option_display_ = false;
    save_allowed_ = false;
    save_readiness_ = SaveReadiness::current;
    loaded_battery_bytes_ = 0; has_run_ = false; battery_saved_for_exit_ = false;
    pixel_format_ = RETRO_PIXEL_FORMAT_0RGB1555;
    av_ = {};
    hardware_ = {}; hardware_requested_ = hardware_open_ = false;
    const auto failed = [&] { const auto reason = error_; Close(); error_ = reason; return false; };
#if NIGHTSHADE_ENABLE_ACHIEVEMENTS
    if (achievements) {
        try {
            achievements_ = std::make_unique<Achievements::Session>(achievements->evaluator, achievements->console,
                                                                    achievements->mode);
        } catch (const std::bad_alloc&) {
            Fail("There is not enough memory to start achievements.");
            return failed();
        }
    }
#endif
    save_base_ = SaveBaseFor(launch.save_directory, launch.game_key);
    if (load_game && !without_game_saves) {
        const auto scope = BatterySnapshot::ScopeDigest(launch.game_key, launch.save_profile_key);
        const auto restored = BatterySnapshot::RecoverRestore(save_base_, scope);
        if (restored != BatterySnapshot::RestoreResult::no_journal &&
            restored != BatterySnapshot::RestoreResult::restored) {
            Fail(restored == BatterySnapshot::RestoreResult::storage_error ?
                "The game's save folder could not be opened safely." :
                "An interrupted save restore could not be verified or completed.");
            return failed();
        }
    }
    const bool playstation = launch.core_id == "swanstation";
    const bool pc_engine = launch.core_id == "mednafen_pce";
    const bool gamewatch = launch.core_id == "gw";
    const bool gearsystem = launch.core_id == "gearsystem";
    const bool genesis = blastem && !sega_cd;
    const bool read_regular_file = gamewatch || gearsystem || genesis || neogeo || dreamcast || psp || staged_homebrew;
    bool streamed_disc = playstation;
    std::size_t psp_payload_offset = 0;
    if (!inspect_options) {
        const std::filesystem::path game_path(launch.game_path);
        std::size_t rom_limit = kMaxRom;
        if (launch.core_id == "melondsds") rom_limit = 512u << 20;
        if (genesis) rom_limit = kBlastEmMaxCartridge;
        if (dreamcast) rom_limit = 16u << 20;
        if (staged_homebrew) rom_limit = 8u << 20;
        if (homebrew_vita) rom_limit = Systems::HomebrewVita::kMaxPackageBytes;
        if (homebrew_dol) rom_limit = Systems::HomebrewDol::kMaxDolBytes;
        if (homebrew_ps2) rom_limit = Systems::HomebrewPs2::kMaxElfBytes;
        const auto extension = LowerExtension(game_path);
        const bool psp_pbp = psp && extension == ".pbp";
        if (psp) rom_limit = psp_pbp ? Systems::HomebrewPsp::kMaxPbpBytes : Systems::HomebrewPsp::kMaxElfBytes;
        if (dreamcast && (system != Systems::System::dreamcast || extension != ".elf")) {
            Fail(std::string(Systems::kDreamcastMediaProblem));
            return failed();
        }
        if (psp && (system != Systems::System::psp || !Systems::IsPspHomebrewExtension(extension))) {
            Fail(std::string(Systems::kPspMediaProblem));
            return failed();
        }
        if ((read_regular_file || pc_engine || sega_cd || saturn) &&
            ((!homebrew_ps2 && Systems::Describe(system).core != launch.core_id) ||
             (!vita_folder && !Systems::Accepts(system, game_path.filename().string())))) {
            if (gamewatch) Fail("Choose an MGW simulator from the Game & Watch library.");
            else if (gearsystem) Fail("Choose a Master System or Game Gear cartridge from its matching library.");
            else if (genesis) Fail("Choose a supported cartridge from the Genesis / Mega Drive library.");
            else if (sega_cd) Fail("Choose a supported disc image from the Sega CD library.");
            else if (neogeo) Fail("Choose a .neo cartridge from the Neo Geo library.");
            else if (saturn) Fail(std::string(Systems::kSaturnMediaProblem));
            else if (homebrew_ps2) Fail("Choose a PlayStation 2 homebrew ELF from its own Library.");
            else Fail("Choose a supported PC Engine cartridge or CD image from the PC Engine library.");
            return failed();
        }
        if (saturn && !Systems::IsCdImageExtension(extension)) {
            Fail(std::string(Systems::kSaturnMediaProblem));
            return failed();
        }
        if (neogeo) {
            if (const auto problem = Systems::NeoGeoFirmwareProblemInDirectory(launch.system_directory); !problem.empty()) {
                Fail(problem);
                return failed();
            }
            std::error_code error;
            const auto bios = std::filesystem::canonical(launch.system_directory, error);
            if (error) {
                Fail("The Neo Geo firmware folder is unavailable.");
                return failed();
            }
            launch_.system_directory = bios.string();
        }
        const bool pc_engine_cd = pc_engine && Systems::IsCdImageExtension(extension);
        streamed_disc = playstation || pc_engine_cd || sega_cd || saturn;
        if (homebrew3ds) {
            try {
                auto prepared = launch.homebrew3ds_root ?
                    Systems::PrepareHomebrew3ds(launch.game_key, {*launch.homebrew3ds_root}) : std::nullopt;
                if (!prepared || prepared->game.path != launch.game_path) {
                    Fail("The selected Nintendo 3DS homebrew file is unsupported or could not be read safely.");
                    return failed();
                }
                rom_ = std::move(prepared->image);
            } catch (const std::bad_alloc&) {
                Fail("There is not enough memory to open this Nintendo 3DS homebrew file.");
                return failed();
            }
        } else if (vita_folder) {
            try {
                if (!Systems::HomebrewVita::FolderPackage(rom_).Write(game_path)) {
                    Fail("The Vita application folder contains unsafe or oversized files, or could not be read.");
                    return failed();
                }
            } catch (const std::bad_alloc&) {
                Fail("There is not enough memory to open this Vita application folder.");
                return failed();
            }
        } else if (streamed_disc) {
            std::error_code error;
            // Keep the selected file itself an ordinary file. Canonicalize its parent so
            // host aliases such as macOS /var also work with the core's anchored reads.
            const auto parent = std::filesystem::canonical(game_path.has_parent_path() ? game_path.parent_path() : ".", error);
            if (error) {
                Fail("The disc folder is unavailable.");
                return failed();
            }
            std::vector<std::uint8_t> firmware;
            if (sega_cd) {
                if (const auto problem = Systems::SegaCdFirmwareProblemInDirectory(launch.system_directory); !problem.empty()) {
                    Fail(problem);
                    return failed();
                }
            }
            if (saturn) {
                if (const auto problem = Systems::SaturnFirmwareProblemInDirectory(launch.system_directory); !problem.empty()) {
                    Fail(problem);
                    return failed();
                }
            }
            if (pc_engine_cd) {
                if (const auto problem = Systems::PceCdFirmwareProblemInDirectory(launch.system_directory); !problem.empty()) {
                    Fail(problem);
                    return failed();
                }
                const auto path = std::filesystem::path(launch.system_directory) / Systems::kPceSystemCard;
                if (!ReadGameFile(path.string(), Systems::kPceSystemCardSize, firmware) ||
                    firmware.size() != Systems::kPceSystemCardSize) {
                    Fail("The PC Engine CD firmware changed during launch. Retry with a readable syscard3.pce.");
                    return failed();
                }
            }
            const auto media = parent / game_path.filename();
            std::string problem;
            Compatibility::Content report{};
            const auto disc = Systems::InspectDiscMedia(media, playstation ? Systems::System::ps1 : system, problem,
                load_game && launch.compatibility_report ? &report : nullptr);
            if (!disc) {
                Fail(problem);
                return failed();
            }
            game_digest_ = *disc;
            if (load_game && launch.compatibility_report) report_content_ = report;
            if (pc_engine_cd) game_digest_ = CombineDigest(*disc, Hash(firmware.data(), firmware.size()));
            launch_.game_path = media.string();
            const auto bios = std::filesystem::canonical(launch.system_directory, error);
            if (!error) launch_.system_directory = bios.string();
        } else if (extension == ".zip" || extension == ".7z") {
            if (!identity || Systems::Describe(identity->system).core != launch.core_id ||
                !Systems::Accepts(identity->system, game_path.filename().string())) {
                Fail("This system cannot open this type of game archive.");
                return failed();
            }
            try {
                std::vector<std::uint8_t> bytes;
                if (!ReadGameFile(launch.game_path, kMaxArchive, bytes)) {
                    Fail("The game archive is unreadable, empty or larger than 128 MiB.");
                    return failed();
                }
                std::string error;
                const auto accepts = [&](std::string_view name) {
                    return Systems::AcceptsArchiveMember(identity->system, name);
                };
                auto game = extension == ".zip" ? Systems::ExtractZipRom(bytes, accepts, error)
                                                 : Systems::Extract7zRom(bytes, accepts, error);
                if (!game) { Fail(error); return failed(); }
                if (game->bytes.size() > rom_limit) {
                    Fail("The cartridge in the game archive is too large for this emulator.");
                    return failed();
                }
                if (api_.save_files && game->bytes.size() > SaveFiles::kLimit) {
                    Fail("The game in the archive is too large for this emulator.");
                    return failed();
                }

                auto& content = archived_.emplace();
                content.member = std::move(game->member_path);
                const std::filesystem::path filename(game->filename);
                content.virtual_path = launch.game_path + "/" + game->filename;
                content.directory = game_path.parent_path().string();
                content.stem = filename.stem().string();
                content.extension = LowerExtension(filename).substr(1);
                rom_ = std::move(game->bytes);
                content.info = {nullptr, launch_.game_path.c_str(), content.member.c_str(), content.directory.c_str(),
                                content.stem.c_str(), content.extension.c_str(), nullptr, rom_.data(), rom_.size(), true, true};
            } catch (const std::bad_alloc&) {
                Fail("There is not enough memory to open this game archive.");
                return failed();
            }
        } else if (!((inspect_identity || read_regular_file || pc_engine) ? ReadGameFile(launch.game_path, rom_limit, rom_) :
                                                Read(launch.game_path, rom_limit, rom_)) || rom_.empty()) {
            Fail("The game is unreadable, empty or larger than this core host supports (" + std::to_string(rom_limit >> 20) + " MiB).");
            return failed();
        }
        if (homebrew_wiiu && !wiiu_bundle && !Systems::HomebrewWiiU::IsDiagnosticRpx(rom_)) {
            Fail("The Wii U diagnostic program has an invalid RPX header.");
            return failed();
        }
        if (homebrew_ps2 && !Systems::HomebrewPs2::IsElf(rom_)) {
            Fail("The PlayStation 2 diagnostic has an invalid R5900 ELF layout.");
            return failed();
        }
        if (homebrew_dol) {
            const auto target = Systems::HomebrewDol::Identify(rom_);
            const auto expected = system == Systems::System::wii ? Systems::HomebrewDol::Console::wii :
                                                                   Systems::HomebrewDol::Console::gamecube;
            if (target != expected) {
                Fail(target == Systems::HomebrewDol::Console::invalid ? "The diagnostic program has an invalid DOL layout." :
                                                                       "The diagnostic DOL belongs to the other Library.");
                return failed();
            }
        }
        if (psp_pbp) {
            const auto payload = Systems::HomebrewPsp::PbpElfOffset(rom_);
            if (!payload) {
                Fail(std::string(Systems::kPspPbpProblem));
                return failed();
            }
            psp_payload_offset = *payload;
        }
        if (gearsystem && rom_.size() <= 512) {
            Fail("The Sega cartridge image is incomplete.");
            return failed();
        }
        if (launch.core_id == "mesens" && (archived_ ? archived_->extension == "bs" : extension == ".bs")) {
            if (const auto problem = Systems::BsxFirmwareProblemInDirectory(launch.system_directory); !problem.empty()) {
                Fail(problem);
                return failed();
            }
        }
        if (!streamed_disc) {
            game_digest_ = Hash(rom_.data(), rom_.size());
            if (load_game && launch.compatibility_report)
                report_content_ = Compatibility::Content{Compatibility::ContentKind::game_bytes, game_digest_};
        }
#if NIGHTSHADE_ENABLE_ACHIEVEMENTS
        if (cartridge) {
            cartridge->service_hash = Achievements::CartridgeHash(cartridge->console, rom_);
            cartridge->content = game_digest_;
            if (cartridge->service_hash.empty()) {
                Fail("The cartridge could not be identified for achievements.");
                return failed();
            }
        }
        if (achievements && achievements->expected_content && game_digest_ != *achievements->expected_content) {
            Fail("The cartridge changed after its achievement set was selected. Reopen Game settings and try again.");
            return failed();
        }
#endif
        if (inspect_identity && !probe_firmware) return Close();
        if (load_game && !without_game_saves) {
            std::error_code ec;
            std::filesystem::create_directories(launch.save_directory, ec);
            if (ec) { Fail("The game's save folder is not writable."); return failed(); }
        }
    }
    if (load_game && transient_homebrew) {
        const auto dolphin_prefix = system == Systems::System::wii ? ".wii-work-" : ".gamecube-work-";
        const auto prefix = homebrew_vita ? ".vita-work-" : homebrew_wiiu ? ".wiiu-work-" :
                            homebrew_dol ? dolphin_prefix : homebrew_ps2 ? ".ps2-work-" : ".3ds-work-";
        homebrew_work_directory_ = CreateHomebrewWorkDirectory(launch.save_directory, prefix);
        if (homebrew_work_directory_.empty()) {
            Fail("A private homebrew working directory could not be opened.");
            return failed();
        }
    }
    std::string staged_path;
    if (load_game && staged_homebrew) {
        int problem = 0;
        const Systems::HomebrewVita::File folder(Systems::OpenDirectoryNoLinks(homebrew_work_directory_, problem));
        const auto name = std::string("diagnostic.") + (wiiu_bundle ? "wuhb" : core_extension);
        staged_path = homebrew_work_directory_ + "/" + name;
        if (folder.fd < 0 || !WriteAt(folder.fd, name, rom_) ||
            (wiiu_bundle && !Systems::HomebrewWiiU::ReadTitle(staged_path, true))) {
            Fail("The homebrew diagnostic could not be staged and verified.");
            return failed();
        }
        if (homebrew_vita && !Systems::HomebrewVita::HasLaunchableArchive(staged_path)) {
            Fail("The PlayStation Vita homebrew package is invalid or exceeds the supported size.");
            return failed();
        }
        launch_.system_directory = homebrew_work_directory_ + "/system";
        launch_.save_directory = homebrew_work_directory_ + "/save";
        if (!homebrew_vita && (::mkdirat(folder.fd, "system", 0700) || ::mkdirat(folder.fd, "save", 0700))) {
            Fail("The homebrew diagnostic storage could not be initialized.");
            return failed();
        }
    }
    if (!staged_homebrew && !launch.settings_directory.empty()) {
        options_file_ = launch.settings_directory + "/" + launch.core_id + "-" +
            Hex(Hash(launch.game_key.data(), launch.game_key.size())) + ".json";
        const auto& descriptor = Systems::Describe(system);
        if (identity && descriptor.engine == Systems::Engine::libretro && descriptor.core == launch.core_id &&
            !launch.save_profile_key.empty()) {
            system_options_id_ = descriptor.id;
            system_options_name_ = launch.core_id + "-" + system_options_id_ + "-defaults.json";
            LoadSystemOptions();
        }
        LoadOptions();
        integer_scaling_ = ConfiguredOption(PictureOption(), OptionScope::game).next_launch == kIntegerScaling;
        const auto filter = ConfiguredOption(ScreenFilterOption(), OptionScope::game).next_launch;
        screen_filter_ = filter == "crt" ? ScreenFilter::crt : filter == "lcd" ? ScreenFilter::lcd : ScreenFilter::off;
        time_controls_ = time_controls_supported_ && ConfiguredOption(TimeControlsOption(), OptionScope::game).next_launch == "on";
    }
    if (inspect_options && launch.core_id == "melondsds") {
        const bool registered = RegisterOptions(DSPrelaunchOptions());
        Close();
        return registered || Fail("The DS setup controls could not be read.");
    }
    if (inspect_options && transient_homebrew) return Close();
    BatterySnapshot::Members before{};
    save_files_.Reset();
    save_files_directory_ = save_base_ + ".virtual";
    if (api_.save_files) {
        save_files_.Activate(save_files_directory_);
        if (load_game) {
            save_files_.SetGame(archived_ ? archived_->virtual_path : launch_.game_path, rom_);
            if (!LoadFiles(before[BatterySnapshot::kCollectionIndex])) return failed();
        }
    }
    api_.set_environment(Environment);
    if (probe_firmware) {
        api_.set_video_refresh([](const void*, unsigned, unsigned, std::size_t) {});
        api_.set_audio_sample([](std::int16_t, std::int16_t) {});
        api_.set_audio_sample_batch([](const std::int16_t*, std::size_t frames) { return frames; });
        api_.set_input_poll([] {});
        api_.set_input_state([](unsigned, unsigned, unsigned, unsigned) -> std::int16_t { return 0; });
    } else {
        api_.set_video_refresh(Video);
        api_.set_audio_sample(AudioSample);
        api_.set_audio_sample_batch(AudioBatch);
        api_.set_input_poll(PollInput);
        api_.set_input_state(Input);
    }
    // These builds do not need retro_init to expose their prelaunch options.
    // Leave renderer setup and machine memory allocation to actual launches.
    if (inspect_options && (launch.core_id == "mupen64plus_next" || dreamcast || psp)) return Close();
    api_.init();
    initialized_ = true;
    if (inspect_options) return Close();
    retro_system_info info{};
    api_.get_system_info(&info);
    if (streamed_disc && !info.need_fullpath) {
        Fail("The emulator core does not support streamed disc images.");
        return failed();
    }
    if ((gamewatch || gearsystem || neogeo || dreamcast || psp || homebrew3ds) && info.need_fullpath) {
        Fail("This emulator core must load games from memory.");
        return failed();
    }
    if (psp && (!info.valid_extensions || std::string_view(info.valid_extensions) != "elf")) {
        Fail("The PSP core must use the ELF-only homebrew build.");
        return failed();
    }
    if (homebrew3ds && (!info.block_extract || !info.valid_extensions ||
                        std::string_view(info.valid_extensions) != "3dsx")) {
        Fail("The Nintendo 3DS core did not report its homebrew-only media support.");
        return failed();
    }
    if (staged_homebrew && (!info.need_fullpath || !info.valid_extensions ||
        !MatchesExtension(info.valid_extensions, core_extension) || (homebrew_dol && !info.block_extract))) {
        Fail("The core did not report full-path support for the diagnostic format.");
        return failed();
    }
    const std::string core_identity = launch.core_id + ":" + launch.core_revision + ":" +
                                      (info.library_version ? info.library_version : "unknown");
    core_digest_ = Hash(core_identity.data(), core_identity.size());
    if (archived_ && (info.block_extract || (info.need_fullpath && !archived_->memory_override && !api_.save_files))) {
        Fail("This emulator cannot open a game directly from this archive.");
        return failed();
    }
    // PCE and BlastEm take cartridge bytes but stream discs by path. Full-path
    // bsnes reads its existing ROM through the protected VFS. Some other cores
    // opt into in-memory content per extension.
    const bool use_memory = !streamed_disc && (pc_engine || genesis || !info.need_fullpath ||
                                              (archived_ && archived_->memory_override));
    const auto& path = staged_homebrew ? staged_path : archived_ ? archived_->virtual_path : launch_.game_path;
    const auto* core_path = homebrew3ds ? "homebrew.3dsx" : (dreamcast || psp) ? "homebrew.elf" : path.c_str();
    const auto bytes = std::span<const std::uint8_t>(rom_).subspan(psp_payload_offset);
    const retro_game_info game{core_path, use_memory ? bytes.data() : nullptr, use_memory ? bytes.size() : 0, nullptr};
    if (!api_.load_game(&game)) {
        Fail((gamewatch || blastem || neogeo || saturn || dreamcast || without_game_saves) && !core_error_.empty() ?
            core_error_ : "The emulator could not load this game.");
        return failed();
    }
    nes_hd_pack_.Reset();
    loaded_ = true;
    if (psp && (api_.serialize_size() || api_.get_memory_size(RETRO_MEMORY_SAVE_RAM) ||
                api_.get_memory_size(RETRO_MEMORY_RTC))) {
        Fail("The PSP homebrew core must run without persistent game saves or save states.");
        return failed();
    }
    // The stock Dolphin and Play! builds export save functions outside the diagnostic scope.
    if (transient_homebrew && !homebrew_dol && !homebrew_ps2 &&
        (api_.serialize_size() || api_.get_memory_size(RETRO_MEMORY_SAVE_RAM) || api_.get_memory_size(RETRO_MEMORY_RTC))) {
        Fail("This homebrew core reported unsupported saves or save states.");
        return failed();
    }
    if (sega_cd) {
        const auto* firmware = api_.get_memory_data(kLoadedFirmwareMemory);
        if (!firmware || api_.get_memory_size(kLoadedFirmwareMemory) != Systems::kSegaCdBiosSize ||
            (load_game && (!api_.get_memory_data(RETRO_MEMORY_SAVE_RAM) ||
                           api_.get_memory_size(RETRO_MEMORY_SAVE_RAM) != 8192))) {
            Fail("The Sega CD core did not provide the selected firmware or game save memory.");
            return failed();
        }
        game_digest_ = CombineDigest(game_digest_, Hash(firmware, Systems::kSegaCdBiosSize));
    }
    if (neogeo) {
        const auto* firmware = api_.get_memory_data(kLoadedFirmwareMemory);
        if (!firmware || api_.get_memory_size(kLoadedFirmwareMemory) != Systems::kNeoGeoFirmwareSize ||
            (load_game && (!api_.get_memory_data(RETRO_MEMORY_SAVE_RAM) ||
                           api_.get_memory_size(RETRO_MEMORY_SAVE_RAM) != Systems::kNeoGeoCardSize))) {
            Fail("The Neo Geo AES core did not provide the selected firmware and memory card.");
            return failed();
        }
        game_digest_ = CombineDigest(game_digest_, Hash(firmware, Systems::kNeoGeoFirmwareSize));
    }
    if (saturn) {
        const auto* firmware_hash = api_.get_memory_data(kLoadedFirmwareDigest);
        Digest firmware{};
        if (!firmware_hash || api_.get_memory_size(kLoadedFirmwareDigest) != firmware.size() ||
            (load_game && (!api_.get_memory_data(RETRO_MEMORY_SAVE_RAM) ||
                           api_.get_memory_size(RETRO_MEMORY_SAVE_RAM) != Systems::kSaturnBackupRamSize))) {
            Fail("The Sega Saturn core did not provide the selected firmware identity and backup RAM.");
            return failed();
        }
        std::memcpy(firmware.data(), firmware_hash, firmware.size());
        game_digest_ = CombineDigest(game_digest_, firmware);
    }
    if (probe_firmware) return Close();
    if (launch.core_id == "swanstation" && (api_.get_memory_size(RETRO_MEMORY_SAVE_RAM) != (128u << 10) ||
                                           !api_.get_memory_data(RETRO_MEMORY_SAVE_RAM))) {
        Fail("The PlayStation core is missing its frontend memory card.");
        return failed();
    }
    if (launch.core_id == "pokemini" && api_.get_memory_size(RETRO_MEMORY_SAVE_RAM) != 8192) {
        Fail("The Pokemon Mini core returned invalid save memory."); return failed();
    }
    // melonDS DS reports a successful load when it has only created a setup
    // error screen. Require an actual console before enabling game saves/history.
    if (launch.core_id == "melondsds" && (!api_.get_memory_data(RETRO_MEMORY_SYSTEM_RAM) ||
        api_.get_memory_size(RETRO_MEMORY_SYSTEM_RAM) < (4u << 20))) {
        Fail(core_error_.empty() ? "The DS could not start. Check this game's BIOS and firmware requirements." : core_error_);
        return failed();
    }
    if (api_.save_files) {
        const auto previous = save_files_.Files();
        api_.save_files();
        if (!save_files_.MatchesSizes(previous)) {
            Fail("The existing game save has incompatible file sizes or could not be loaded. It was preserved.");
            return failed();
        }
    }
    api_.get_system_av_info(&av_);
    if (homebrew_wiiu) LimitWiiuDiagnosticOutput(av_);
    if (homebrew_ps2) LimitPlayDiagnosticOutput(av_);
    if (!ValidAV(av_)) { Fail("The emulator returned unsupported video or audio timing."); return failed(); }
    if (staged_homebrew && !hardware_requested_) {
        Fail("The homebrew core did not request an OpenGL context.");
        return failed();
    }
    if (hardware_requested_) {
        if (!host_.OpenHardware(hardware_, av_.geometry)) {
            host_.CloseHardware();
            Fail("The emulator's graphics context could not open."); return failed();
        }
        hardware_open_ = true;
        hardware_.context_reset();
        if (!host_.LeaveHardware()) { Fail("The game display could not be restored."); return failed(); }
        if (shutdown_) { Fail("The emulator could not initialize its graphics."); return failed(); }
    }
    for (unsigned player = 0; player < joypad_ports_; ++player)
        api_.set_controller_port_device(player, RETRO_DEVICE_JOYPAD);
    if (without_game_saves) return true;
    if (!LoadRam(before)) return failed();
#if NIGHTSHADE_ENABLE_ACHIEVEMENTS
    if (achievements_) {
        const auto identity = SnapshotIdentity();
        if (!achievements_->BindIdentity({identity.content, identity.scope, achievements->set_revision})) {
            Fail("The achievement session could not verify this game and player profile.");
            return failed();
        }
    }
#endif
    if (resume) {
        if (!OpenFrameResume(before)) return failed();
    } else if (!launch_.save_profile_key.empty() && !FrameResume::Forget(save_base_)) {
        Fail("Could not clear the previous frame checkpoint before starting this game. Check storage and retry.");
        return failed();
    }
    save_allowed_ = true;
    if (!launch_.save_profile_key.empty() && SaveStatus() != SaveReadiness::unavailable)
        CaptureBatterySnapshot(BatterySnapshot::Phase::before, before);
    return true;
}
bool Session::AllowsPlayback(Playback playback) const {
    if (playback == Playback::normal) return true;
    if (!loaded_ || shutdown_ || !time_controls_ || hardware_open_ ||
        (playback == Playback::rewind && rewind_failed_)) return false;
#if NIGHTSHADE_ENABLE_ACHIEVEMENTS
    if (achievements_) {
        using Achievements::Action;
        return achievements_->Allows(playback == Playback::fast_forward ? Action::fast_forward :
                                    playback == Playback::slow_motion ? Action::slow_motion : Action::rewind);
    }
#endif
    return true;
}
bool Session::Run(Playback playback) {
    if (!loaded_ || active_.load() != this || shutdown_) return false;
    if (playback == Playback::rewind || !AllowsPlayback(playback)) return false;
    battery_saved_for_exit_ = false;
    if (hardware_open_ && !host_.EnterHardware()) {
        shutdown_ = true; return Fail("The emulator's graphics context could not resume.");
    }
    if (time_controls_ && AllowsPlayback(Playback::rewind) && ++frame_number_ % kRewindFrameInterval == 0)
        rewind_capture_.emplace();
    playback_ = playback;
    api_.run();
    playback_ = Playback::normal;
    if (hardware_open_ && !host_.LeaveHardware()) {
        shutdown_ = true; return Fail("The game display could not be restored.");
    }
    has_run_ = true;
#if NIGHTSHADE_ENABLE_ACHIEVEMENTS
    if (!shutdown_ && achievements_) achievements_->EndFrame({api_.get_memory_data, api_.get_memory_size});
#endif
    if (!shutdown_ && rewind_capture_ && !rewind_capture_->pixels.empty()) CaptureRewindPoint();
    rewind_capture_.reset();
    if (shutdown_ && launch_.core_id == "gw")
        return Fail(core_error_.empty() ? "The Game & Watch simulator stopped." : core_error_);
    if (shutdown_ && launch_.core_id == "azahar" && !core_error_.empty()) return Fail(core_error_);
    if (save_readiness_ != SaveReadiness::failed) save_readiness_ = SaveReadiness::pending;
    return !shutdown_;
}
void Session::ClearRewindHistory() {
    rewind_history_.clear();
    rewind_capture_.reset();
    rewind_bytes_ = 0;
    frame_number_ = 0;
}
void Session::CaptureRewindPoint() {
    auto& point = *rewind_capture_;
    const auto size = api_.serialize_size();
    if (!size || size > kMaxRewindPart) {
        rewind_failed_ = true;
        ClearRewindHistory();
        return;
    }
    try {
        point.state.core.resize(size);
        if (Serialize(point.state.core.data(), size)) {
#if NIGHTSHADE_ENABLE_ACHIEVEMENTS
            if (achievements_) {
                auto progress = achievements_->SaveProgress();
                // Skip a sample when the evaluator cannot provide matching progress.
                if (!progress) return;
                point.state.progress = std::move(*progress);
            }
#endif
            point.frame_number = frame_number_;
            const auto bytes = point.Bytes();
            if (bytes > kMaxRewindBytes) return;
            while (rewind_bytes_ + bytes > kMaxRewindBytes || rewind_history_.size() >= kMaxRewindPoints) {
                rewind_bytes_ -= rewind_history_.front().Bytes();
                rewind_history_.pop_front();
            }
            rewind_history_.push_back(std::move(point));
            rewind_bytes_ += bytes;
            return;
        }
    } catch (const std::bad_alloc&) {
        // History is optional; keep the running game on allocation failure.
    }
    rewind_failed_ = true;
    ClearRewindHistory();
}
void Session::DropNewestRewindPoint() {
    rewind_bytes_ -= rewind_history_.back().Bytes();
    rewind_history_.pop_back();
}
bool Session::RewindFrame() {
    if (active_.load() != this || !AllowsPlayback(Playback::rewind)) return false;
    error_.clear();
    while (!rewind_history_.empty() && rewind_history_.back().frame_number >= frame_number_)
        DropNewestRewindPoint();
    if (rewind_history_.empty()) return false;
    auto& point = rewind_history_.back();
    SavedState previous;
    playback_ = Playback::rewind;
    const bool restored = RestoreState(point.state.core, point.state.progress, previous);
    playback_ = Playback::normal;
    if (!restored) {
        rewind_failed_ = true;
        ClearRewindHistory();
        return false;
    }
    frame_number_ = point.frame_number;
    undo_load_state_.reset();
    auto image = point.image;
    image.pixels = point.pixels.data();
    host_.Video(image);
    DropNewestRewindPoint();
    return true;
}
void Session::IdleAchievements() {
#if NIGHTSHADE_ENABLE_ACHIEVEMENTS
    if (loaded_ && !shutdown_ && achievements_) achievements_->Idle();
#endif
}
bool Session::Close() {
    if (active_.load() != this) return true;
    const bool saved = !loaded_ || !save_allowed_ || SaveRamForExit();
#if NIGHTSHADE_ENABLE_ACHIEVEMENTS
    achievements_.reset();
#endif
    const bool context_current = !hardware_open_ || host_.EnterHardware();
    if (loaded_) api_.unload_game();
    if (initialized_) api_.deinit();
    if (hardware_open_) {
        if (context_current && hardware_.context_destroy) hardware_.context_destroy();
        host_.CloseHardware();
    }
    hardware_open_ = hardware_requested_ = false; hardware_ = {};
    loaded_ = initialized_ = save_allowed_ = inspecting_identity_ = false;
    update_option_display_ = nullptr;
    save_files_.Reset();
    archived_.reset();
    nes_hd_pack_.Reset();
    rom_.clear();
    report_content_.reset();
    exit_battery_.reset();
    undo_load_state_.reset();
    ClearRewindHistory();
    if (!homebrew_work_directory_.empty()) {
        std::error_code error;
        std::filesystem::remove_all(homebrew_work_directory_, error);
        homebrew_work_directory_.clear();
        if (error) {
            active_ = nullptr;
            return Fail("The private homebrew working directory could not be removed.");
        }
    }
    active_ = nullptr;
    return saved && (context_current || Fail("The emulator's graphics context was lost during shutdown."));
}
bool Session::LoadRam(BatterySnapshot::Members& members) {
    for (std::size_t slot = 0; slot < kBatteryMemory.size(); ++slot) {
        const auto kind = kBatteryMemory[slot];
        const auto size = api_.get_memory_size(kind);
        if (!size) continue;
        auto* memory = api_.get_memory_data(kind);
        if (size > kMaxState || !memory) return Fail("The emulator returned invalid save memory.");
        const std::string path = save_base_ + BatterySnapshot::extensions[slot];
        std::error_code ec;
        const bool exists = std::filesystem::exists(path, ec);
        if (ec) return Fail("The existing save cannot be read. It has been left unchanged.");
        if (!exists) continue;
        std::vector<std::uint8_t> data;
        if (!Read(path, kMaxState, data))
            return Fail("The existing save has the wrong size or cannot be read. It has been left unchanged.");
        // Pinned mGBA exposes its 128 KiB autodetection buffer before a GBA game
        // runs, then the detected EEPROM/SRAM/flash size. Restore legitimate raw
        // saves into that buffer before the first instruction; do not run the
        // game to discover its size (that would race its first save read/write).
        const bool gba_auto = kind == RETRO_MEMORY_SAVE_RAM && launch_.core_id == "mgba" &&
            av_.geometry.base_width == 240 && av_.geometry.base_height == 160 && size == 131072;
        const bool gba_size = data.size() == 512 || data.size() == 8192 || data.size() == 32768 ||
            data.size() == 65536 || data.size() == 131072;
        if (data.size() != size && !(gba_auto && gba_size))
            return Fail("The existing save has the wrong size or cannot be read. It has been left unchanged.");
        std::memcpy(memory, data.data(), data.size());
        if (kind == RETRO_MEMORY_SAVE_RAM) loaded_battery_bytes_ = data.size();
        members[slot] = {data.size(), Hash(data.data(), data.size())};
    }
    return true;
}
bool Session::SaveRam() {
    battery_saved_for_exit_ = false;
    return WriteRam(false);
}
bool Session::SaveRamForExit() {
    if (battery_saved_for_exit_) return true;
    battery_saved_for_exit_ = WriteRam(true);
    return battery_saved_for_exit_;
}
SaveReadiness Session::SaveStatus() const {
    if (!loaded_ || !save_allowed_) return SaveReadiness::unavailable;
    // A protected file collection may contain different saves for different games.
    if (save_files_.Files().empty() && !save_files_.Failed() && !api_.get_memory_size(RETRO_MEMORY_SAVE_RAM) &&
        !api_.get_memory_size(RETRO_MEMORY_RTC)) return SaveReadiness::unavailable;
    return save_readiness_;
}
bool Session::WriteRam(bool exiting) {
    if (loaded_ && RunsWithoutGameSaves(launch_.core_id)) {
        error_.clear();
        return true;
    }
    if (!loaded_ || !save_allowed_) return false;
    save_readiness_ = SaveReadiness::failed;
    const bool snapshot = exiting && !launch_.save_profile_key.empty();
    BatterySnapshot::Members after{};
    auto* collection = snapshot ? &after[BatterySnapshot::kCollectionIndex] : nullptr;
    if (api_.save_files && !SaveFileCollection(collection)) return false;
    for (std::size_t slot = 0; slot < kBatteryMemory.size(); ++slot) {
        const auto kind = kBatteryMemory[slot];
        auto size = api_.get_memory_size(kind);
        if (!size) continue;
        // Closing before the first frame must not expand an existing GBA save
        // to the core's temporary autodetection-buffer size.
        if (kind == RETRO_MEMORY_SAVE_RAM && !has_run_ && loaded_battery_bytes_ && loaded_battery_bytes_ < size)
            size = loaded_battery_bytes_;
        const auto* data = static_cast<const std::uint8_t*>(api_.get_memory_data(kind));
        const auto failure = "Could not finish saving the game. Check free space and the save folder, then retry.";
        if (size > kMaxState || !data) return Fail(failure);
        std::vector<std::uint8_t> final_ram;
        if (exiting && has_run_ && kind == RETRO_MEMORY_SAVE_RAM && api_.exit_save_ram) {
            try { final_ram.resize(size); }
            catch (const std::bad_alloc&) { return Fail(failure); }
            if (!api_.exit_save_ram(final_ram.data(), final_ram.size()))
                return Fail("The emulator could not collect the final save. Try saving again.");
            data = final_ram.data();
        }
        if (!Write(save_base_ + BatterySnapshot::extensions[slot], {data, size})) return Fail(failure);
        if (snapshot) after[slot] = {size, Hash(data, size)};
    }
    save_readiness_ = SaveReadiness::current;
    if (snapshot) {
        exit_battery_ = after;
        if (SaveStatus() != SaveReadiness::unavailable) CaptureBatterySnapshot(BatterySnapshot::Phase::after, after);
    }
    error_.clear();
    return true;
}
void Session::CaptureBatterySnapshot(BatterySnapshot::Phase phase, const BatterySnapshot::Members& members) {
    try {
        switch (BatterySnapshot::Publish(save_base_, phase, SnapshotIdentity(), members)) {
        case BatterySnapshot::Result::published: return;
        case BatterySnapshot::Result::directory_sync_failed:
            host_.Message("A verified battery snapshot was written, but its folder could not be synchronized.");
            return;
        case BatterySnapshot::Result::failed:
            host_.Message("Could not verify and publish the battery snapshot.");
            return;
        }
    } catch (const std::bad_alloc&) {
        // The live game and its ordinary save remain usable without a snapshot.
    }
}
bool Session::LoadFiles(BatterySnapshot::Member& member) {
    const auto path = save_base_ + ".savefs";
    std::error_code error;
    const bool exists = std::filesystem::exists(path, error);
    if (!exists && !error) return true;
    std::vector<std::uint8_t> bytes;
    if (error || !Read(path, kMaxState + 8192, bytes) || bytes.size() < 72 ||
        std::memcmp(bytes.data(), "NSFILES1", 8) ||
        !std::equal(game_digest_.begin(), game_digest_.end(), bytes.begin()+8))
        return Fail("The existing game save is unreadable or belongs to different game content. It was preserved.");
    const auto checksum = Hash(bytes.data()+72, bytes.size()-72);
    if (!std::equal(checksum.begin(), checksum.end(), bytes.begin()+40) ||
        !save_files_.Decode({bytes.begin()+72, bytes.end()}))
        return Fail("The existing game save is damaged. It was preserved.");
    member = {bytes.size(), Hash(bytes.data(), bytes.size())};
    return true;
}
bool Session::SaveFileCollection(BatterySnapshot::Member* member) {
    api_.save_files();
    if (save_files_.Failed()) return Fail("The emulator could not collect the game save. Try saving again.");
    if (save_files_.Files().empty()) return true;
    auto payload = save_files_.Encode();
    std::vector<std::uint8_t> bytes(72);
    std::memcpy(bytes.data(), "NSFILES1", 8);
    std::copy(game_digest_.begin(), game_digest_.end(), bytes.begin()+8);
    const auto checksum = Hash(payload.data(), payload.size());
    std::copy(checksum.begin(), checksum.end(), bytes.begin()+40);
    bytes.insert(bytes.end(), payload.begin(), payload.end());
    if (!Write(save_base_ + ".savefs", bytes))
        return Fail("Could not finish saving the game. Check free space and the save folder, then retry.");
    if (member) *member = {bytes.size(), Hash(bytes.data(), bytes.size())};
    return true;
}
bool Session::Serialize(void* data, std::size_t size) {
    if (hardware_open_ && !host_.EnterHardware()) { shutdown_ = true; return false; }
    const bool result = api_.serialize(data, size);
    if (hardware_open_ && !host_.LeaveHardware()) { shutdown_ = true; return false; }
    return result;
}
bool Session::Unserialize(const void* data, std::size_t size) {
    if (hardware_open_ && !host_.EnterHardware()) { shutdown_ = true; return false; }
    const bool result = api_.unserialize(data, size);
    if (hardware_open_ && !host_.LeaveHardware()) { shutdown_ = true; return false; }
    return result;
}
bool Session::AllowsSaveStates() const {
    if (RunsWithoutGameSaves(launch_.core_id)) return false;
#if NIGHTSHADE_ENABLE_ACHIEVEMENTS
    if (achievements_) return achievements_->Allows(Achievements::Action::save_state);
#endif
    return true;
}
FrameResume::Identity Session::FrameIdentity() const {
    // Cold launch must use the same emulation settings as the running frame.
    // Core options are sorted by key. Neither keys nor values contain a NUL.
    self_update_sha256 sha{};
    self_update_sha256_start(&sha);
    self_update_sha256_add(&sha, core_digest_.data(), core_digest_.size());
    for (const auto& [key, option] : options_) {
        self_update_sha256_add(&sha, key.c_str(), key.size() + 1);
        self_update_sha256_add(&sha, option.selected.c_str(), option.selected.size() + 1);
    }
    Digest digest;
    self_update_sha256_finish(&sha, digest.data());
    return {SnapshotIdentity(), digest};
}
FrameResume::SaveResult Session::SaveFrameResume() {
    using FrameResume::SaveResult;
    if (!loaded_ || !has_run_ || shutdown_ || !battery_saved_for_exit_ || !exit_battery_ || api_.exit_save_ram ||
        !AllowsSaveStates()) return SaveResult::unavailable;
    const auto size = api_.serialize_size();
    if (!size || size > FrameResume::kMaxFrame) return SaveResult::unavailable;
    std::vector<std::uint8_t> progress;
#if NIGHTSHADE_ENABLE_ACHIEVEMENTS
    if (achievements_) {
        auto checkpoint = achievements_->SaveProgress();
        if (!checkpoint) return SaveResult::unavailable;
        progress = std::move(*checkpoint);
    }
#endif
    try {
        std::vector<std::uint8_t> state(size);
        if (Serialize(state.data(), state.size()) &&
            FrameResume::Publish(save_base_, FrameIdentity(), *exit_battery_, state, progress)) {
            error_.clear();
            return SaveResult::saved;
        }
    } catch (const std::bad_alloc&) {
        // Battery storage succeeded independently of the optional checkpoint.
    }
    Fail("Could not save the frame checkpoint. The game save is available.");
    return SaveResult::failed;
}
bool Session::OpenFrameResume(const BatterySnapshot::Members& loaded) {
    using FrameResume::LoadResult;
    const auto size = api_.serialize_size();
    if (!AllowsSaveStates() || !size || size > FrameResume::kMaxFrame)
        return Fail("This emulator does not provide a supported frame checkpoint.");
    const auto result = FrameResume::Load(save_base_, FrameIdentity(), loaded,
        [&](auto state, auto progress) {
            SavedState previous;
            return RestoreState(state, progress, previous);
        });
    switch (result) {
    case LoadResult::restored: return true;
    case LoadResult::missing: return Fail("There is no saved frame to continue. Choose Play to start the game.");
    case LoadResult::mismatch: return Fail("The game, emulator, settings or save changed. Choose Play to use the current game save.");
    case LoadResult::unreadable: return Fail("The saved frame could not be verified. Choose Play to use the current game save.");
    case LoadResult::rejected: return false; // RestoreState kept the core's exact error.
    }
    return false;
}
bool Session::SaveState(unsigned slot) {
    if (!loaded_ || shutdown_ || slot > 9) return Fail("No game or invalid save-state slot.");
    if (RunsWithoutGameSaves(launch_.core_id))
        return Fail("Save states are unavailable in this homebrew adapter.");
    if (!AllowsSaveStates()) return Fail("Hardcore mode disables save states.");
    const auto size = api_.serialize_size();
    if (!size || size > kMaxState) return Fail("This core does not provide a supported save state.");
    std::vector<std::uint8_t> progress;
#if NIGHTSHADE_ENABLE_ACHIEVEMENTS
    if (achievements_) {
        auto checkpoint = achievements_->SaveProgress();
        if (!checkpoint) return Fail("Achievement progress could not be saved. The previous state was preserved.");
        progress = std::move(*checkpoint);
    }
#endif
    const bool with_progress = !progress.empty();
    const auto header = with_progress ? kStateProgressHeader : kStateHeader;
    std::vector<std::uint8_t> bytes;
    try {
        bytes.resize(header + size + progress.size());
    } catch (const std::bad_alloc&) {
        return Fail("There is not enough memory to create a save state.");
    }
    if (!Serialize(bytes.data() + header, size)) return Fail("The emulator could not create a save state.");
    std::memcpy(bytes.data(), with_progress ? "NSSTATE2" : "NSSTATE1", 8);
    std::copy(game_digest_.begin(), game_digest_.end(), bytes.begin() + 8);
    std::copy(core_digest_.begin(), core_digest_.end(), bytes.begin() + 40);
    EncodeStateSize(bytes.data() + kStateIdentityEnd, size);
    if (with_progress) {
        EncodeStateSize(bytes.data() + kStateIdentityEnd + 8, progress.size());
        std::copy(progress.begin(), progress.end(), bytes.begin() + header + size);
    }
    const auto checksum = StateChecksum(bytes, header);
    std::copy(checksum.begin(), checksum.end(), bytes.begin() + header - checksum.size());
    if (!Write(save_base_ + ".state" + std::to_string(slot), bytes)) return Fail("Could not write the save state. The previous state was preserved.");
    error_.clear();
    return true;
}
bool Session::LoadState(unsigned slot) {
    if (!loaded_ || shutdown_ || slot > 9) return Fail("No game or invalid save-state slot.");
    if (RunsWithoutGameSaves(launch_.core_id))
        return Fail("Save states are unavailable in this homebrew adapter.");
    if (!AllowsSaveStates()) return Fail("Hardcore mode disables save states.");
    std::vector<std::uint8_t> bytes;
    try {
        if (!Read(save_base_ + ".state" + std::to_string(slot), kMaxState + kStateProgressHeader + kMaxProgressSection, bytes) ||
            bytes.size() < kStateHeader) return Fail("The save state is missing or unreadable.");
    } catch (const std::bad_alloc&) {
        return Fail("There is not enough memory to read the save state.");
    }
    const bool version_two = std::memcmp(bytes.data(), "NSSTATE2", 8) == 0;
    const auto header = version_two ? kStateProgressHeader : kStateHeader;
    if ((!version_two && std::memcmp(bytes.data(), "NSSTATE1", 8) != 0) ||
        !std::equal(game_digest_.begin(), game_digest_.end(), bytes.begin() + 8) ||
        !std::equal(core_digest_.begin(), core_digest_.end(), bytes.begin() + 40))
        return Fail("This save state belongs to another game or emulator version.");
    if (bytes.size() < header) return Fail("The save state is incomplete.");
    const auto core_size = DecodeStateSize(bytes.data() + kStateIdentityEnd);
    const auto progress_size = version_two ? DecodeStateSize(bytes.data() + kStateIdentityEnd + 8) : 0;
    if (!core_size || core_size > kMaxState || progress_size > kMaxProgressSection ||
        core_size + progress_size != bytes.size() - header) return Fail("The save state is incomplete.");
    const auto checksum = StateChecksum(bytes, header);
    if (!std::equal(checksum.begin(), checksum.end(), bytes.begin() + header - checksum.size()))
        return Fail("The save state's checksum does not match. It was not loaded.");
    const auto body = std::span<const std::uint8_t>(bytes).subspan(header);
    SavedState previous;
    if (!RestoreState(body.first(core_size), body.subspan(core_size), previous)) return false;
    undo_load_state_ = std::move(previous);
    ClearRewindHistory();
    return true;
}
bool Session::UndoLoadState() {
    if (RunsWithoutGameSaves(launch_.core_id)) return Fail("Save states are unavailable in this homebrew adapter.");
    if (!AllowsSaveStates()) return Fail("Hardcore mode disables save states.");
    if (!CanUndoLoadState()) return Fail("Load a save state before using Undo.");
    SavedState previous;
    if (!RestoreState(undo_load_state_->core, undo_load_state_->progress, previous)) return false;
    undo_load_state_.reset();
    ClearRewindHistory();
    return true;
}
bool Session::RestoreState(std::span<const std::uint8_t> state,
                           [[maybe_unused]] std::span<const std::uint8_t> progress, SavedState& previous) {
    const auto old_size = api_.serialize_size();
    if (!old_size || old_size > kMaxState) return Fail("The current session cannot be protected before restoring a state.");
#if NIGHTSHADE_ENABLE_ACHIEVEMENTS
    if (achievements_) {
        if (!progress.empty() && !achievements_->ProgressMatches(progress))
            return Fail("This save state's achievement progress belongs to another game, player or achievement set, or is damaged.");
        auto checkpoint = achievements_->SaveProgress();
        if (!checkpoint) return Fail("The current achievement progress could not be protected before restoring a state.");
        previous.progress = std::move(*checkpoint);
    }
#endif
    try {
        previous.core.resize(old_size);
    } catch (const std::bad_alloc&) {
        return Fail("There is not enough memory to protect the running game before restoring a state.");
    }
    if (!Serialize(previous.core.data(), previous.core.size())) return Fail("Could not protect the current session before restoring a state.");
    const auto rollback_core = [&] {
        if (Unserialize(previous.core.data(), previous.core.size()) && !shutdown_) return true;
        shutdown_ = true;
        save_allowed_ = false;
        undo_load_state_.reset();
        return Fail("The emulator could not recover the running game. Existing saves were preserved.");
    };
    if (!Unserialize(state.data(), state.size()) || shutdown_) {
        if (!rollback_core()) return false;
        return Fail("The emulator rejected this save state.");
    }
#if NIGHTSHADE_ENABLE_ACHIEVEMENTS
    if (achievements_) {
        if (progress.empty()) achievements_->Reset(); // Legacy states contain no achievement checkpoint.
        else {
            const auto restored = achievements_->RestoreProgress(progress, previous.progress);
            if (restored != Achievements::ProgressResult::restored) {
                if (!rollback_core()) return false;
                if (restored == Achievements::ProgressResult::disabled) {
                    undo_load_state_.reset();
                    return Fail("The game state was kept. Achievement progress could not be recovered and is disabled until the game is restarted.");
                }
                return Fail("The achievement runtime rejected this save state. The running game and its progress were kept.");
            }
        }
    }
#endif
    battery_saved_for_exit_ = false;
    if (save_readiness_ != SaveReadiness::failed) save_readiness_ = SaveReadiness::pending;
    error_.clear();
    return true;
}
bool Session::SetOption(const std::string& key, const std::string& value) {
    const auto found = options_.find(key);
    if (found == options_.end() || !Contains(found->second, value)) return false;
    if (found->second.selected == value) return true;
    found->second.selected = value;
    variables_changed_ = true;
    if (update_option_display_ && !updating_option_display_) {
        updating_option_display_ = true;
        update_option_display_();
        updating_option_display_ = false;
    }
    return true;
}
std::string Session::FactoryOption(const CoreOption& option) const {
    if (option.key == kPictureScaleOption || option.key == kScreenFilterOption || option.key == kTimeControlsOption)
        return option.default_value;
    const auto initial = launch_.options.find(option.key);
    return initial != launch_.options.end() && Contains(option, initial->second) ? initial->second : option.default_value;
}
std::string Session::SystemOption(const CoreOption& option) const {
    const auto configured = system_options_.find(option.key);
    return configured != system_options_.end() && Contains(option, configured->second) ?
        configured->second : FactoryOption(option);
}
CoreOption Session::ConfiguredOption(CoreOption option, OptionScope scope) const {
    option.next_launch = SystemOption(option);
    if (scope == OptionScope::game) {
        const auto saved = saved_options_.find(option.key);
        if (saved != saved_options_.end() && Contains(option, saved->second)) option.next_launch = saved->second;
        else option.inherits_system_default = HasSystemDefaults();
    }
    return option;
}
bool Session::RegisterOptions(std::vector<CoreOption> options) {
    std::map<std::string, CoreOption> parsed;
    std::vector<std::string> order;
    if (options.size() > 256) return false;
    for (auto& option : options) {
        if (option.key.empty() || option.values.empty() || parsed.contains(option.key)) return false;
        if (option.key == kPictureScaleOption || option.key == kScreenFilterOption || option.key == kTimeControlsOption) continue;
        if (option.key == NesHdPack::kOption) {
            const auto game = Systems::ParseKey(launch_.game_key);
            if (!game || game->system != Systems::System::nes) continue;
        }
        // SwanStation defaults to two digital ports when this option is absent.
        if (launch_.core_id == "swanstation" && option.key == "swanstation_ControllerPorts_MultitapMode") continue;
        if (option.label.empty()) option.label = option.key;
        if (!Contains(option, option.default_value)) option.default_value = option.values.front().value;
        option.selected = SystemOption(option);
        const auto stored = saved_options_.find(option.key);
        const auto current = options_.find(option.key);
        if (stored != saved_options_.end() && Contains(option, stored->second)) option.selected = stored->second;
        if (current != options_.end() && Contains(option, current->second.selected)) option.selected = current->second.selected;
        order.push_back(option.key); parsed.emplace(option.key, std::move(option));
    }
    options_ = std::move(parsed); option_order_ = std::move(order);
    return true;
}
std::vector<CoreOption> Session::Options(OptionScope scope) const {
    std::vector<CoreOption> result;
    if (scope == OptionScope::system && !HasSystemDefaults()) return result;
    for (const auto& key : option_order_)
        result.push_back(ConfiguredOption(options_.at(key), scope));
    if (!options_file_.empty()) {
        if (time_controls_supported_) {
            auto controls = TimeControlsOption();
            controls.selected = time_controls_ ? "on" : "off";
            result.push_back(ConfiguredOption(std::move(controls), scope));
        }
        auto filter = ScreenFilterOption();
        filter.selected = screen_filter_ == ScreenFilter::crt ? "crt" : screen_filter_ == ScreenFilter::lcd ? "lcd" : "off";
        result.push_back(ConfiguredOption(std::move(filter), scope));
        auto picture = PictureOption();
        picture.selected = integer_scaling_ ? kIntegerScaling : kFitScaling;
        result.push_back(ConfiguredOption(std::move(picture), scope));
    }
    return result;
}
std::optional<OptionValues> Session::ReadSystemOptions(int directory) const {
    const int fd = ::openat(directory, system_options_name_.c_str(), O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) return errno == ENOENT ? std::optional<OptionValues>(std::in_place) : std::nullopt;
    struct stat status{};
    const bool valid = ::fstat(fd, &status) == 0 && S_ISREG(status.st_mode) && status.st_nlink == 1 &&
        status.st_size > 0 && status.st_size <= 65536;
    auto* stream = valid ? ::fdopen(fd, "rb") : nullptr;
    if (!stream) { ::close(fd); return {}; }
    const auto close_stream = [](FILE* file) { std::fclose(file); };
    const std::unique_ptr<FILE, decltype(close_stream)> file(stream, close_stream);
    std::vector<std::uint8_t> bytes;
    if (!ReadContents(file.get(), 65536, bytes)) return {};
    const auto json = nlohmann::json::parse(bytes, nullptr, false);
    if (!json.is_object() || json.value("schema", nlohmann::json{}) != "nightshade-system-options/1" ||
        json.value("core", nlohmann::json{}) != launch_.core_id ||
        json.value("system", nlohmann::json{}) != system_options_id_ ||
        json.value("profile", nlohmann::json{}) != launch_.save_profile_key) return {};
    return DecodeOptionValues(json);
}
void Session::LoadSystemOptions() {
    const OptionsDirectory directory(launch_.settings_directory, Systems::DirectoryCreation::never);
    if (directory.fd < 0 && directory.error == ENOENT) return;
    auto values = directory.fd >= 0 ? ReadSystemOptions(directory.fd) : std::nullopt;
    if (values) { system_options_ = std::move(*values); return; }
    system_options_warning_ = "System defaults could not be read. Factory values are in use.";
    if (!inspecting_identity_) host_.Notification(system_options_warning_);
}
bool Session::WriteSystemOptions(const OptionValues& values) {
    if (!HasSystemDefaults()) return Fail("System defaults require a saved player profile.");
    if (!system_options_warning_.empty()) return Fail(system_options_warning_);
    const nlohmann::json json{{"schema", "nightshade-system-options/1"}, {"core", launch_.core_id},
        {"system", system_options_id_}, {"profile", launch_.save_profile_key}, {"values", values}};
    const auto encoded = json.dump(2) + "\n";
    if (encoded.size() > 65536 || values.size() > 256) return Fail("The system defaults exceed the supported size.");
    const OptionsDirectory directory(launch_.settings_directory, Systems::DirectoryCreation::missing);
    if (directory.fd < 0 || ::flock(directory.fd, LOCK_EX | LOCK_NB) != 0)
        return Fail("Could not open this player's system settings folder. Check storage and retry.");
    const auto previous = ReadSystemOptions(directory.fd);
    if (!previous || *previous != system_options_)
        return Fail("System defaults changed while these settings were open. Reopen Game settings to try again.");
    if (!WriteAt(directory.fd, system_options_name_, {reinterpret_cast<const std::uint8_t*>(encoded.data()), encoded.size()}))
        return Fail("System defaults could not be saved. Check storage and retry.");
    system_options_ = values;
    error_.clear();
    return true;
}
void Session::LoadOptions() {
    std::vector<std::uint8_t> bytes;
    std::error_code ec;
    const auto status = std::filesystem::symlink_status(options_file_, ec);
    if (ec == std::errc::no_such_file_or_directory || (!ec && !std::filesystem::exists(status))) return;
    const auto warn = [&] {
        options_warning_ = "Saved game settings could not be read. Nightshade defaults are in use; the original file was kept: " + options_file_;
        if (!inspecting_identity_) host_.Notification(options_warning_);
    };
    if (ec || !std::filesystem::is_regular_file(status) || !Read(options_file_, 65536, bytes)) { warn(); return; }
    const auto json = nlohmann::json::parse(bytes, nullptr, false);
    if (!json.is_object() || json.value("schema", nlohmann::json{}) != "nightshade-core-options/1" ||
        json.value("core", nlohmann::json{}) != launch_.core_id || json.value("game", nlohmann::json{}) != launch_.game_key) {
        warn(); return;
    }
    auto parsed = DecodeOptionValues(json);
    if (!parsed) { warn(); return; }
    saved_options_ = std::move(*parsed);
    if (json.contains("player_one_mapping")) {
        Eden::ButtonMapping invalid;
        invalid.fill(-1);
        const auto mapping = Eden::Settings::Mapping(json, nlohmann::json::json_pointer("/player_one_mapping"), invalid);
        if (Eden::ValidMapping(mapping)) player_one_mapping_ = mapping;
        else player_one_mapping_warning_ = "The saved button mapping is invalid. Profile controls are in use. Change a button or restore profile defaults to repair it.";
    }
}
bool Session::WriteOptions(const std::map<std::string, std::string>& values, std::optional<Eden::ButtonMapping> mapping) {
    if (options_file_.empty()) return Fail("This game has no settings folder configured.");
    if (!options_warning_.empty()) return Fail(options_warning_);
    nlohmann::json json{{"schema", "nightshade-core-options/1"}, {"core", launch_.core_id},
        {"game", launch_.game_key}, {"values", values}};
    if (mapping) json["player_one_mapping"] = Eden::Settings::MappingJson(*mapping);
    const auto encoded = json.dump(2) + "\n";
    if (encoded.size() > 65536 || values.size() > 256) return Fail("The game settings exceed the supported size.");
    std::error_code ec;
    std::filesystem::create_directories(launch_.settings_directory, ec);
    if (ec || !Write(options_file_, {reinterpret_cast<const std::uint8_t*>(encoded.data()), encoded.size()}))
        return Fail("Game settings could not be saved. The previous choices were kept. Check storage and retry.");
    saved_options_ = values;
    player_one_mapping_ = mapping;
    player_one_mapping_warning_.clear();
    error_.clear();
    return true;
}
bool Session::SaveOption(const std::string& key, const std::string& value, OptionScope scope) {
    const bool system = scope == OptionScope::system;
    if (!system && !player_one_mapping_warning_.empty()) return Fail(kRepairMappingBeforeWrite);
    const auto found = options_.find(key);
    const auto* option = key == kPictureScaleOption ? &PictureOption() :
        key == kScreenFilterOption ? &ScreenFilterOption() :
        key == kTimeControlsOption && time_controls_supported_ ? &TimeControlsOption() :
        found != options_.end() ? &found->second : nullptr;
    if (!option || !Contains(*option, value)) return Fail("That setting is unavailable in this core.");
    auto next = system ? system_options_ : saved_options_;
    if (value == (system ? FactoryOption(*option) : SystemOption(*option))) next.erase(key);
    else next[key] = value;
    return system ? WriteSystemOptions(next) : WriteOptions(next, player_one_mapping_);
}
bool Session::ResetOptions(OptionScope scope) {
    if (scope == OptionScope::system) return WriteSystemOptions({});
    if (!player_one_mapping_warning_.empty()) return Fail(kRepairMappingBeforeWrite);
    return WriteOptions({}, player_one_mapping_);
}
bool Session::SavePlayerOneMapping(std::optional<Eden::ButtonMapping> mapping) {
    if (mapping && !Eden::ValidMapping(*mapping)) return Fail("Choose a different DualSense button for each game button.");
    return WriteOptions(saved_options_, mapping);
}
bool Session::Environment(unsigned command, void* data) {
    auto* self = active_.load();
    if (!self) return false;
    if (command == RETRO_ENVIRONMENT_SHUTDOWN) { self->shutdown_ = true; return true; }
    if (command == RETRO_ENVIRONMENT_GET_INPUT_BITMASKS) return true;
    if (command == RETRO_ENVIRONMENT_SET_HW_SHARED_CONTEXT) return self->launch_.core_id == "cemu";
    if (command == RETRO_ENVIRONMENT_SET_VARIABLE && !data) return true;
    if (!data) return false;
    switch (command) {
    case NesHdPack::kReadFile: {
        if (self->launch_.core_id != "fceumm") return false;
        auto& request = *static_cast<NesHdPack::Request*>(data);
        if (!request.name) return true;
        if (self->loaded_ || self->inspecting_identity_) return false;
        const auto option = self->options_.find(std::string(NesHdPack::kOption));
        if (option == self->options_.end() || option->second.selected != "enabled") return false;
        try {
            return self->nes_hd_pack_.Read(self->launch_.game_path, request);
        } catch (const std::bad_alloc&) {
            return false;
        }
    }
#if NIGHTSHADE_ENABLE_ACHIEVEMENTS
    case RETRO_ENVIRONMENT_SET_MEMORY_MAPS:
        return self->achievements_ && self->achievements_->SetMemoryMap(*static_cast<const retro_memory_map*>(data));
#endif
    case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY:
    case RETRO_ENVIRONMENT_GET_CORE_ASSETS_DIRECTORY:
        if (self->launch_.core_id == "flycast" ||
            self->launch_.core_id == "ppsspp" || self->launch_.core_id == "azahar") {
            *static_cast<const char**>(data) = nullptr;
            return false;
        }
        *static_cast<const char**>(data) = self->launch_.system_directory.c_str();
        return true;
    case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY:
        if (self->launch_.core_id == "azahar") {
            const bool ready = !self->homebrew_work_directory_.empty();
            *static_cast<const char**>(data) = ready ? self->homebrew_work_directory_.c_str() : nullptr;
            return ready;
        }
        if (self->inspecting_identity_ || self->launch_.core_id == "flycast" || self->launch_.core_id == "ppsspp") {
            *static_cast<const char**>(data) = nullptr;
            return false;
        }
        *static_cast<const char**>(data) = self->api_.save_files ? self->save_files_directory_.c_str() : self->launch_.save_directory.c_str(); return true;
    case RETRO_ENVIRONMENT_SET_CONTENT_INFO_OVERRIDE: {
        if (!self->archived_) return false;
        const auto* options = static_cast<const retro_system_content_info_override*>(data);
        for (std::size_t i = 0; i < 64 && options[i].extensions; ++i) {
            if (!MatchesExtension(options[i].extensions, self->archived_->extension)) continue;
            self->archived_->memory_override = !options[i].need_fullpath;
            return self->archived_->memory_override;
        }
        return false;
    }
    case RETRO_ENVIRONMENT_GET_GAME_INFO_EXT: {
        if (!self->archived_ || !self->archived_->memory_override) return false;
        const auto* info = &self->archived_->info;
        std::memcpy(data, &info, sizeof(info));
        return true;
    }
    case RETRO_ENVIRONMENT_GET_VFS_INTERFACE: {
        auto* info = static_cast<retro_vfs_interface_info*>(data);
        if (self->inspecting_identity_ || !self->api_.save_files || info->required_interface_version > 3)
            return false;
        info->iface = self->save_files_.Activate(self->save_files_directory_); return true;
    }
    case RETRO_ENVIRONMENT_GET_CAN_DUPE: *static_cast<bool*>(data) = true; return true;
    case RETRO_ENVIRONMENT_GET_FASTFORWARDING:
        if (!self->time_controls_) return false;
        *static_cast<bool*>(data) = self->playback_ == Playback::fast_forward;
        return true;
    case RETRO_ENVIRONMENT_GET_LANGUAGE: *static_cast<unsigned*>(data) = RETRO_LANGUAGE_ENGLISH; return true;
    case RETRO_ENVIRONMENT_GET_CORE_OPTIONS_VERSION: *static_cast<unsigned*>(data) = 2; return true;
    case RETRO_ENVIRONMENT_GET_MESSAGE_INTERFACE_VERSION: *static_cast<unsigned*>(data) = 1; return true;
    case RETRO_ENVIRONMENT_GET_LOG_INTERFACE: static_cast<retro_log_callback*>(data)->log = Log; return true;
    case RETRO_ENVIRONMENT_GET_RUMBLE_INTERFACE:
        if (self->inspecting_identity_) return false;
        static_cast<retro_rumble_interface*>(data)->set_rumble_state = Rumble; return true;
    case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT: {
        const auto format = *static_cast<retro_pixel_format*>(data);
        if (format != RETRO_PIXEL_FORMAT_0RGB1555 && format != RETRO_PIXEL_FORMAT_RGB565 && format != RETRO_PIXEL_FORMAT_XRGB8888) return false;
        self->pixel_format_ = format; return true;
    }
    case RETRO_ENVIRONMENT_GET_PREFERRED_HW_RENDER:
        if (self->launch_.core_id != "vita3k" && self->launch_.core_id != "cemu" &&
            self->launch_.core_id != "dolphin" && self->launch_.core_id != "play") return false;
        *static_cast<unsigned*>(data) = RETRO_HW_CONTEXT_OPENGL_CORE;
        return true;
    case RETRO_ENVIRONMENT_SET_HW_RENDER: {
        if (self->launch_.core_id == "ppsspp") return false;
        auto& request = *static_cast<retro_hw_render_callback*>(data);
        if (self->launch_.core_id == "azahar" || self->inspecting_identity_ || self->loaded_ ||
            self->hardware_requested_ || !request.context_reset ||
            !self->host_.SupportsHardware(request)) return false;
        request.get_current_framebuffer = HardwareFramebuffer;
        request.get_proc_address = HardwareProcAddress;
        self->hardware_ = request;
        self->hardware_requested_ = true;
        return true;
    }
    case RETRO_ENVIRONMENT_SET_VARIABLES: {
        const auto* variables = static_cast<const retro_variable*>(data);
        std::vector<CoreOption> options;
        for (unsigned i = 0; i < 256 && variables[i].key; ++i) {
            if (!variables[i].value) continue;
            std::string text = Text(variables[i].value, 65536);
            const auto separator = text.find("; ");
            if (separator == text.npos) continue;
            CoreOption option;
            option.key = Text(variables[i].key, 128); option.label = text.substr(0, separator);
            text.erase(0, separator + 2);
            while (!text.empty() && option.values.size() < RETRO_NUM_CORE_OPTION_VALUES_MAX) {
                const auto at = text.find('|');
                const auto value = text.substr(0, at);
                if (!value.empty() && value.size() <= 4096) option.values.push_back({value, value});
                if (at == text.npos) break;
                text.erase(0, at + 1);
            }
            if (option.values.empty()) continue;
            options.push_back(std::move(option));
        }
        return self->RegisterOptions(std::move(options));
    }
    case RETRO_ENVIRONMENT_SET_CORE_OPTIONS:
    case RETRO_ENVIRONMENT_SET_CORE_OPTIONS_INTL: {
        const auto* definitions = command == RETRO_ENVIRONMENT_SET_CORE_OPTIONS ?
            static_cast<const retro_core_option_definition*>(data) : static_cast<const retro_core_options_intl*>(data)->us;
        if (!definitions) return false;
        std::vector<CoreOption> options;
        for (unsigned i = 0; i < 256 && definitions[i].key; ++i) options.push_back(DescribeOption(definitions[i]));
        return self->RegisterOptions(std::move(options));
    }
    case RETRO_ENVIRONMENT_SET_CORE_OPTIONS_V2:
    case RETRO_ENVIRONMENT_SET_CORE_OPTIONS_V2_INTL: {
        const auto* v2 = command == RETRO_ENVIRONMENT_SET_CORE_OPTIONS_V2 ?
            static_cast<const retro_core_options_v2*>(data) : static_cast<const retro_core_options_v2_intl*>(data)->us;
        if (!v2 || !v2->definitions) return false;
        std::map<std::string, std::string> categories;
        if (v2->categories) for (unsigned i = 0; i < 64 && v2->categories[i].key; ++i)
            categories[Text(v2->categories[i].key, 128)] = Text(v2->categories[i].desc, 512);
        std::vector<CoreOption> options;
        for (unsigned i = 0; i < 256 && v2->definitions[i].key; ++i) {
            const auto& definition = v2->definitions[i];
            auto option = DescribeOption(definition);
            const auto category = Text(definition.category_key, 128);
            option.category = categories.contains(category) ? categories.at(category) : category;
            options.push_back(std::move(option));
        }
        return self->RegisterOptions(std::move(options));
    }
    case RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY: {
        const auto* display = static_cast<const retro_core_option_display*>(data);
        const auto option = self->options_.find(Text(display->key, 128));
        if (option == self->options_.end()) return false;
        option->second.visible = display->visible; return true;
    }
    case RETRO_ENVIRONMENT_SET_CORE_OPTIONS_UPDATE_DISPLAY_CALLBACK:
        self->update_option_display_ = static_cast<const retro_core_options_update_display_callback*>(data)->callback; return true;
    case RETRO_ENVIRONMENT_SET_VARIABLE: {
        const auto* variable = static_cast<const retro_variable*>(data);
        return variable->key && variable->value && self->SetOption(variable->key, variable->value);
    }
    case RETRO_ENVIRONMENT_GET_VARIABLE: {
        auto* variable = static_cast<retro_variable*>(data);
        if (!variable->key) return false;
        if (self->launch_.core_id == "vita3k") {
            const std::string_view key(variable->key);
            if (key == "vita3k_backend_renderer") variable->value = "opengl";
            else if (key == "vita3k_cpu_opt" || key == "vita3k_http_enable" ||
                     key == "vita3k_psn_signed_in") variable->value = "disabled";
            else if (key == "vita3k_memory_mapping" &&
                     self->launch_.options.contains("vita3k_memory_mapping") &&
                     self->launch_.options.at("vita3k_memory_mapping") == "disabled")
                variable->value = "disabled";
            else variable->value = nullptr; // Keep the diagnostic at the pinned core's defaults.
            return variable->value != nullptr;
        }
        if (self->launch_.core_id == "cemu") {
            const std::string_view key(variable->key);
            if (key == "cemu_gpu_api") variable->value = "OpenGL";
            else if (key == "cemu_cpu_mode") variable->value = "singlecore_interpreter";
            else if (key == "cemu_internal_resolution") variable->value = "1280x720";
            else variable->value = nullptr; // Keep the diagnostic at the pinned core's defaults.
            return variable->value != nullptr;
        }
        if (self->launch_.core_id == "dolphin") {
            const std::string_view key(variable->key);
            if (key == "dolphin_cpu_core") variable->value = "5"; // Cached Interpreter
            else if (key == "dolphin_dsp_hle") variable->value = "enabled";
            else if (key == "dolphin_wiimote_default_device") variable->value = "upright";
            else if (key == "dolphin_main_cpu_thread" || key == "dolphin_fastmem" || key == "dolphin_fastmem_arena" ||
                     key == "dolphin_cheats_enabled" || key == "dolphin_cheats_import" ||
                     key == "dolphin_bluetooth_passthrough" || key == "dolphin_dsu_enabled") variable->value = "disabled";
            else variable->value = nullptr;
            return variable->value != nullptr;
        }
        if (self->launch_.core_id == "play") {
            const std::string_view key(variable->key);
            if (key == "play_res_multi") variable->value = "1x";
            else if (key == "play_presentation_mode") variable->value = "Fill Screen";
            else if (key == "play_bilinear_filtering") variable->value = "false";
            else variable->value = nullptr;
            return variable->value != nullptr;
        }
        const auto found = self->options_.find(variable->key);
        variable->value = found == self->options_.end() ? nullptr : found->second.selected.c_str();
        return variable->value != nullptr;
    }
    case RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE:
        *static_cast<bool*>(data) = self->variables_changed_; self->variables_changed_ = false; return true;
    case RETRO_ENVIRONMENT_SET_SYSTEM_AV_INFO: {
        auto av = *static_cast<retro_system_av_info*>(data);
        if (self->launch_.core_id == "cemu") LimitWiiuDiagnosticOutput(av);
        if (self->launch_.core_id == "play") LimitPlayDiagnosticOutput(av);
        if (!self->ValidAV(av)) return false;
        // A live hardware target has a fixed allocation for this session.
        if (self->hardware_open_ && (av.geometry.max_width != self->av_.geometry.max_width ||
            av.geometry.max_height != self->av_.geometry.max_height)) return false;
        self->av_ = av; return true;
    }
    case RETRO_ENVIRONMENT_SET_GEOMETRY: {
        const auto geometry = *static_cast<retro_game_geometry*>(data);
        auto candidate = self->av_;
        // SET_GEOMETRY cannot increase the originally negotiated maximum size.
        candidate.geometry.base_width = geometry.base_width;
        candidate.geometry.base_height = geometry.base_height;
        candidate.geometry.aspect_ratio = geometry.aspect_ratio;
        if (!self->ValidAV(candidate)) return false;
        self->av_ = candidate; return true;
    }
    case RETRO_ENVIRONMENT_SET_MESSAGE: {
        const auto* message = static_cast<retro_message*>(data);
        if (message->msg && !self->inspecting_identity_) self->host_.Notification(message->msg);
        if (message->msg && self->launch_.core_id == "azahar") self->core_error_ = message->msg;
        return true;
    }
    case RETRO_ENVIRONMENT_SET_MESSAGE_EXT: {
        const auto* message = static_cast<retro_message_ext*>(data);
        if (message->msg) {
            if (!self->inspecting_identity_) self->host_.Notification(message->msg);
            if (message->level == RETRO_LOG_ERROR) self->core_error_ = message->msg;
        }
        return true;
    }
    case RETRO_ENVIRONMENT_SET_INPUT_DESCRIPTORS:
    case RETRO_ENVIRONMENT_SET_CONTROLLER_INFO:
    case RETRO_ENVIRONMENT_SET_SUPPORT_NO_GAME: return true;
    default: return false;
    }
}
void Session::Video(const void* pixels, unsigned width, unsigned height, std::size_t pitch) {
    auto* self = active_.load();
    if (!self || !pixels) return; // duplicate frame: retain the last frame
    if (pixels == RETRO_HW_FRAME_BUFFER_VALID && self->hardware_open_ && width && height &&
        width <= self->av_.geometry.max_width && height <= self->av_.geometry.max_height) {
        self->host_.HardwareVideo(width, height, self->hardware_.bottom_left_origin); return;
    }
    const auto bytes = self->pixel_format_ == RETRO_PIXEL_FORMAT_XRGB8888 ? 4u : 2u;
    if (self->hardware_open_ || pixels == RETRO_HW_FRAME_BUFFER_VALID || !width || !height || width > 4096 || height > 4096 ||
        pitch < width * bytes || pitch > (1u << 20)) {
        self->shutdown_ = true;
        self->Fail("The core produced an unsupported video frame."); return;
    }
    self->host_.Video({pixels, width, height, pitch, self->pixel_format_});
    if (!self->rewind_capture_) return;
    const auto row = static_cast<std::size_t>(width) * bytes;
    if (height > kMaxRewindPart / row) return;
    auto& point = *self->rewind_capture_;
    try {
        point.pixels.resize(row * height);
        const auto* source = static_cast<const std::uint8_t*>(pixels);
        for (unsigned y = 0; y < height; ++y)
            std::memcpy(point.pixels.data() + y * row, source + y * pitch, row);
        point.image = {nullptr, width, height, row, self->pixel_format_};
    } catch (const std::bad_alloc&) {
        self->rewind_failed_ = true;
        self->ClearRewindHistory();
    }
}
std::uintptr_t Session::HardwareFramebuffer() {
    auto* self = active_.load();
    return self && self->hardware_open_ ? self->host_.HardwareFramebuffer() : 0;
}
retro_proc_address_t Session::HardwareProcAddress(const char* name) {
    auto* self = active_.load();
    return self && self->hardware_open_ && name ? self->host_.HardwareProcAddress(name) : nullptr;
}
void Session::AudioSample(std::int16_t left, std::int16_t right) {
    const std::int16_t samples[]{left, right};
    AudioBatch(samples, 1);
}
std::size_t Session::AudioBatch(const std::int16_t* samples, std::size_t frames) {
    auto* self = active_.load();
    if (!self || !samples || frames > 65536) return 0;
    if (self->playback_ == Playback::normal && self->av_.timing.sample_rate > 0)
        self->host_.Audio({samples, frames * 2}, self->av_.timing.sample_rate);
    return frames;
}
void Session::PollInput() { if (auto* self = active_.load()) self->host_.PollInput(); }
std::int16_t Session::Input(unsigned port, unsigned device, unsigned index, unsigned id) {
    auto* self = active_.load();
    if (!self) return 0;
    // GW numbers its pointer after both digital controllers.
    const bool gw_pointer = self->launch_.core_id == "gw" && port == 2 && device == RETRO_DEVICE_POINTER;
    if (!gw_pointer && port >= self->joypad_ports_) return 0;
    return self->host_.Input(port, device, index, id);
}
bool Session::Rumble(unsigned port, retro_rumble_effect effect, std::uint16_t strength) {
    auto* self = active_.load();
    return self && port < self->joypad_ports_ && self->host_.Rumble(port, effect, strength);
}
void Session::Log(retro_log_level, const char* format, ...) {
    auto* self = active_.load();
    if (!self || !format) return;
    char text[2048];
    va_list args;
    va_start(args, format);
    std::vsnprintf(text, sizeof(text), format, args);
    va_end(args);
    self->host_.Message(text);
}
} // namespace Nightshade::Retro
