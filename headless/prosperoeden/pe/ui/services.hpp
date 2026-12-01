// ProsperoEden - What the launcher screens ask of the application.
// Copyright (C) 2026 BlackBearReloaded
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "pe/gfx/image.hpp"

#include <array>
#include <chrono>
#include <cstdint>
#include <string>
#include <vector>
#include <atomic>
#include <optional>
#include <utility>
#include "../../../game_collections.h"
#include "../../../graphics_recovery.h"
#include "../../../multiplayer.h"
#include "../../../multiplayer_directory.h"
#include "../../../systems/catalog.h"
#include "../../../systems/discovery.h"

namespace pe::ui
{

// One pressed button (a first press, or a repeat of a held direction or shoulder button).
enum class Key : std::uint8_t
{
    cross,
    circle,
    square,
    triangle,
    options,
    l1,
    r1,
    up,
    down,
    left,
    right,
};

// A newer release of the app, listed on homebrew.page (or on GitHub: Services::update_source).
struct UpdateOffer
{
    std::string version;      // its name: "v1.000.060"
    std::uint64_t size = 0;   // its download in bytes; 0 when not known
    bool installable = false; // the app can install it itself (otherwise it is only announced)
    std::string notes;        // what the developer wrote on the release (plain text); may be empty
    bool notes_truncated = false; // the notes were cut; the rest is on the release's page
    // A test build (Settings > Diagnostics > Test builds): a pre-release on GitHub, and its title
    // there ("Nightshade v1.010.008 (test release)"; may be empty). Installed as any other release.
    bool test_build = false;
    std::string title;
};
// Where installing it is.
enum class UpdatePhase : std::uint8_t
{
    idle,
    starting,
    downloading,
    unpacking,
    ready,
    applying,
    cancelled,
    failed,
};
struct UpdateStatus
{
    UpdatePhase phase = UpdatePhase::idle;
    std::uint64_t done = 0;
    std::uint64_t total = 0; // 0 while not known
    std::string error;       // why it failed (English, technical)
};

// An app of Settings > Apps (pe/ui/apps_list.hpp) as the console has it, and its newest release.
enum class AppOffer : std::uint8_t
{
    none,    // nothing to install: no release found, or it is installed as an image
    get,     // not installed: its release can be
    update,  // a newer release than the one installed
    current, // installed, and the release is not newer
};
// Why no release is offered.
enum class AppProblem : std::uint8_t
{
    none,
    no_release,   // neither its own repository nor the original project has one
    offline,      // GitHub could not be reached
    rate_limited, // GitHub's limit for requests without an account
    no_file,      // the release has no <title ID>.zip
    no_hash,      // no SHA256SUMS line for it and no digest: it can't be checked
    bad_hash,     // its SHA256SUMS line is malformed, or differs from GitHub's digest
    moved,        // the repository moved to another account: nothing is taken from one not named
    unreadable,   // anything else in GitHub's answer
};
struct AppState
{
    bool looked = false;    // where it is was looked at (needs the filesystem access)
    std::string installed;  // its content version; empty: not installed (or not known)
    bool image = false;     // installed as an image: it opens, it isn't updated here
    bool checked = false;   // GitHub has answered, or failed to
    AppOffer offer = AppOffer::none;
    AppProblem problem = AppProblem::none;
    std::string release;    // the newest release's tag
    std::string repository; // where that release is
    bool fallback = false;  // it is the original project's: the app's own repository has none yet
    std::uint64_t size = 0; // its ZIP's size in bytes
};
// Installing one.
enum class AppPhase : std::uint8_t
{
    idle,
    starting,    // sending the self-update helper
    downloading, // done/total are bytes of the ZIP
    unpacking,
    installing,  // the helper puts the files in place
    installed,
    cancelled,
    failed,
};
struct AppJob
{
    AppPhase phase = AppPhase::idle;
    int app = -1;           // its place in kApps
    bool fresh = false;     // a new install (otherwise an update)
    std::uint64_t done = 0;
    std::uint64_t total = 0;
    std::string version;    // installed: the version put in place
    std::string error;      // failed: why (English, technical)
    bool no_loader = false; // failed: no payload loader took the helper
};
// Opening one.
enum class AppOpen : std::uint8_t
{
    closing,    // the launch payload waits for this app to close: close it now
    no_loader,  // no payload loader is listening
    not_listed, // the console doesn't list the app yet: the homebrew loader has not scanned it
    refused,    // anything else (the reason says what)
};

// Settings > Diagnostics > Back up to USB (headless/backup.h): the app's data folder copied to a
// USB drive. A drive it can go to.
struct BackupDrive
{
    std::string path;        // /mnt/usb0
    std::uint64_t free = 0;  // bytes it can still take, when known
    bool free_known = false; // a PS5 title can't ask: false there
};
enum class BackupPhase : std::uint8_t
{
    idle,      // nothing runs: the drives and the size as last looked at
    looking,   // looking for the drives and measuring what a backup copies
    measuring, // a backup reads what it copies
    copying,   // done_files and done_bytes of files and bytes
    done,      // until finish_backup, as each of the three below
    cancelled,
    failed,
    no_room,   // the drive lacks room: before anything was written (room_known), or it filled up
};
struct BackupStatus
{
    BackupPhase phase = BackupPhase::idle;
    bool access = true;      // false: without filesystem access there is nothing to back up
    bool measured = false;   // files and bytes are known
    std::uint64_t files = 0; // what a backup copies
    std::uint64_t bytes = 0;
    std::string problem;     // the data folder could not be read: why (English)
    std::vector<BackupDrive> drives;
    int drive = -1;          // the one a backup goes to
    std::uint64_t done_files = 0;
    std::uint64_t done_bytes = 0;
    // done: the backup's folder. Otherwise what is left on the drive, its name ending in
    // .incomplete (empty: nothing was left).
    std::string folder;
    std::string error;       // failed: why (English)
    bool room_known = false; // no_room before anything was written: what it needs and has
    std::uint64_t needed = 0;
    std::uint64_t free = 0;
};

// A game file in the games folder.
struct Game
{
    std::string name;
    std::string format; // "NSP" or "XCI"
    std::string size;   // "1.2 GB"
    std::string file;   // its name in the games folder
    std::string cover;  // image path; empty without cover art
    std::uint64_t title_id = 0;
    std::string addons;        // "Update 1.2.0, 2 DLC"; empty without either
    std::string addons_short;  // the same where there is little room: "v1.2.0, 2 DLC"
    std::string language;      // the language the game will use
    std::string language_note; // set when that is not the chosen one
    // Its mods, and how many of them are switched on. The launcher counts them (Services::mods)
    // when it takes the list and whenever they change. With the game's Mods switch off
    // (Services::mods_enabled) none is on.
    int mods = 0;
    int mods_on = 0;
    bool mods_enabled = true;
    // The download sources that have the game (their names, in the order they are set up in): it
    // can be downloaded from any of them, again once deleted. Empty for a game only on the console.
    std::vector<std::string> sources;
    // Which game it is on the sources (the same on all of them; Download::key); empty without.
    std::string key;
    // Not on the console yet: on its sources only. Its file is the name it gets in roms/.
    bool remote = false;
    // For one on its sources only: the path it is played from where it lies, without downloading
    // it first, when one of them sends its games so (sources.json "stream": true); empty when it
    // is downloaded first. play_file (launch_commit.hpp) tells what playing it starts.
    std::string stream;
    Nightshade::Systems::System system = Nightshade::Systems::System::switch1;
    // A game can be browsed and favorited while its engine or required files are missing.
    // Launch rechecks this through Services rather than trusting the scan's snapshot.
    std::string launch_problem;
};

struct PhoneTransferSession {
    std::string url, label, error;
    bool receives_save = false;
};

struct CoverEntry { std::string name, path; bool directory = false; };
struct CoverFolder { std::vector<CoverEntry> entries; std::string error; bool limited = false; };
struct CoverChange { bool ok = false; std::string path, error; bool custom = false; };

// A download source: a place on the network with Switch games (headless/remote/remote.h).
struct SourceInfo
{
    std::string name;
    std::string address;
    bool refreshing = false; // its game list is being read
    bool online = false;     // the last look at it worked
    std::string error;       // why the last look failed, or what is wrong with its entry (English)
    int games = 0;
};
struct Sources
{
    bool configured = false; // sources.json names at least one source
    std::string setup_file;  // where sources.json goes
    std::string error;       // what is wrong with sources.json itself (English)
    std::vector<SourceInfo> list;
    // Changes when a source's games, their covers or the downloaded files changed: the Library
    // reads its list again.
    std::uint64_t generation = 0;
    int ftp_port = 2121; // the console's FTP server, which writes the downloads; it has to run
};

// The sync of a game's save data with the profile's save store (save-sync.json): before the game
// starts, and once the menu is back after it ended.
enum class SaveSyncStage : std::uint8_t
{
    idle,
    working,
    conflict, // both changed since they were last the same: the player chooses (choose_save_data)
    done,
    failed,
};
enum class SaveSyncOutcome : std::uint8_t
{
    same,       // nothing to do
    uploaded,   // the console's save data went to the server
    downloaded, // the server's replaced the console's (the console's is in the backups)
    kept,       // a conflict left as it is
    no_game,    // the server does not have the game, so it cannot keep its save data
};
struct SaveSync
{
    SaveSyncStage stage = SaveSyncStage::idle;
    bool before = true;      // before the game starts; false: after it ended
    std::string game;        // its name
    std::string profile;     // the profile's name
    std::string server;      // where it syncs to: "alex on http://nas:3000"
    SaveSyncOutcome outcome = SaveSyncOutcome::same; // done: what happened
    std::string error;       // failed: why (English, technical)
    // Failed because the server is older than the save sync takes (shown until the player confirms
    // it): its version and the oldest one taken.
    bool too_old = false;
    std::string server_version;
    std::string needed_version;
    // A conflict: when each was last changed (seconds since 1970, 0: not known), and the device
    // that changed the server's.
    std::int64_t console_time = 0;
    std::int64_t server_time = 0;
    std::string server_device;
};
// What the player chose in a conflict.
enum class SaveChoice : std::uint8_t
{
    console, // the console's goes to the server
    server,  // the server's replaces the console's
    neither, // both stay as they are
};

// Settings > Save sync: each profile and where it keeps its save data (save-sync.json).
struct SaveSyncProfile
{
    std::string name;
    bool current = false; // the one playing
    bool linked = false;  // its entry names a server
    std::string server;   // where: "player @ http://nas:3000" (who, when known)
    std::string note;     // what is wrong with its entry (English); empty when nothing
};
struct SaveSyncSetup
{
    std::vector<SaveSyncProfile> profiles;
    std::string error; // save-sync.json cannot be read (English): nothing syncs
    bool automatic = true;
    std::string file;  // where save-sync.json is, for editing it over FTP
};
// A server a profile can be paired with: a download source whose kind of server can pair.
struct PairServer
{
    std::string name;
    std::string address;
};
// A pairing: the code shown, approved on the server signed in as the profile's user.
enum class PairingStage : std::uint8_t
{
    idle,
    asking,  // the server is asked for a code
    waiting, // the code shows: approve it on the server
    done,    // approved: the profile syncs with that user
    failed,  // see error; denied and expired say so
};
struct PairingStatus
{
    PairingStage stage = PairingStage::idle;
    std::string profile;  // its name
    std::string server;   // the server's name
    std::string code;     // to tell the request on the server's page
    std::string address;  // the page that approves it, the code in it (the QR code)
    int seconds_left = 0; // until the code expires
    std::string user;     // done: who it signed in as
    bool denied = false;  // failed: the player said no on the server
    bool expired = false; // failed: nobody approved it in time
    std::string error;    // failed otherwise (English)
};

// A game in the download queue.
enum class DownloadState : std::uint8_t
{
    queued,
    downloading,
    verifying, // one that goes on from where it was: what its files have is read first, for the check
               // of their contents (done goes up to where it goes on)
    failed,
};
struct Download
{
    std::string key;     // which game it is (Game::key)
    std::string file;    // its file in roms/ once downloaded (from this source)
    std::string name;
    std::string source;  // the name of the source it comes from
    std::string cover;
    DownloadState state = DownloadState::queued;
    std::uint64_t done = 0;
    std::uint64_t total = 0; // 0 when not known
    std::uint64_t rate = 0;  // bytes a second while it downloads; 0 when not known yet
    std::string error;       // why it failed (English, technical)
};

struct Recent
{
    std::string file;
    std::string title;
    std::string cover;
    Nightshade::Systems::System system = Nightshade::Systems::System::switch1;
    unsigned played_seconds = 0;
    bool last_exit_saved = false;
    std::string last_frame{};
    bool resumable_frame = false;
};

// The home screen's content.
struct Home
{
    bool setup_ready = false;
    std::string status;    // a setup or launch problem; empty when there is none
    bool launch_failed = false; // the status is about the game that just failed to start
    std::string safe_launch_file;
    Eden::GraphicsRecovery::Mode graphics_retry = Eden::GraphicsRecovery::Mode::none;
    std::string last_file; // the last game played; empty before the first one
    bool last_exists = false;
    std::string last_title;
    std::string last_caption;
    bool last_caption_warning = false; // the caption says what is wrong with the game
    std::string last_cover;
    // What the last game comes with, when it can be started: its title ID, its update and DLC
    // (as Game::addons) and the language it will use. Its mods are counted by the launcher.
    std::uint64_t last_title_id = 0;
    std::string last_addons;
    std::string last_language;
    int last_mods = 0;
    int last_mods_on = 0;
    std::vector<Recent> recents; // at most eight
    std::string system_status;
};

// Button mapping: which DualSense button presses each of the game's buttons, on every controller.
// The game's buttons: A B X Y L R ZL ZR + - and the two stick presses; the DualSense buttons:
// Cross Circle Square Triangle L1 R1 L2 R2 L3 R3 Options Create Touchpad. A mapping never names
// a DualSense button twice (headless/button_mapping.h).
constexpr int kGameButtons = 12;
constexpr int kPadButtons = 13;
using ButtonMapping = std::array<int, kGameButtons>;
constexpr ButtonMapping kDefaultMapping = {1, 0, 3, 2, 4, 5, 6, 7, 10, 12, 8, 9};
// The game button takes the DualSense button; the one that had it gets this one's old one.
inline ButtonMapping assign_button(ButtonMapping mapping, int game, int pad)
{
    for (int other = 0; other < kGameButtons; ++other)
        if (other != game && mapping[static_cast<std::size_t>(other)] == pad)
            mapping[static_cast<std::size_t>(other)] = mapping[static_cast<std::size_t>(game)];
    mapping[static_cast<std::size_t>(game)] = pad;
    return mapping;
}

// The launcher's own menu buttons (Settings > Controls > Menu keybinds): which face button presses
// each core menu action. Only the four face buttons take part, each once; the D-pad, the shoulders
// and Options stay fixed (headless/button_mapping.h). The action order is select, back, secondary,
// game settings, matching Key's first four (cross, circle, square, triangle).
constexpr int kMenuActions = 4;
using MenuBinding = std::array<int, kMenuActions>; // menu action -> face button (Cross 0 Triangle 3)
constexpr MenuBinding kDefaultMenuBinding = {0, 1, 2, 3};
// The menu action a pressed face button means under this binding; the buttons that are not part of
// it pass through unchanged.
inline Key menu_key_for(Key pressed, const MenuBinding &binding)
{
    const int physical = static_cast<int>(pressed);
    if (physical < 0 || physical >= kMenuActions)
        return pressed;
    for (int action = 0; action < kMenuActions; ++action)
        if (binding[static_cast<std::size_t>(action)] == physical)
            return static_cast<Key>(action);
    return pressed;
}
// An action takes the face button; the action that had it gets this one's old one.
inline MenuBinding assign_menu(MenuBinding binding, int action, int pad)
{
    if (action < 0 || action >= kMenuActions || pad < 0 || pad >= kMenuActions) return binding;
    for (int other = 0; other < kMenuActions; ++other)
        if (other != action && binding[static_cast<std::size_t>(other)] == pad)
            binding[static_cast<std::size_t>(other)] = binding[static_cast<std::size_t>(action)];
    binding[static_cast<std::size_t>(action)] = pad;
    return binding;
}

// One of the people who play on this console.
struct Profile
{
    std::string name;
    bool playing = false; // games start as this one
};

// The overlay's chip corners, in the order Preferences::hud_corner counts them (settings_store.h
// persists the same four by key). Shared by Settings > Video and a game's own Video settings.
inline constexpr const char *kHudCornerNames[] = {"Top left", "Top right", "Bottom left", "Bottom right"};
// The overlay's chip sizes, in the order Preferences::hud_size counts them (settings_store.h
// persists the same three by key): regular is 1x, medium one and a half, large twice over.
inline constexpr const char *kHudSizeNames[] = {"Regular", "Medium", "Large"};

// Settings > Performance > Speed limit, as percentages of the console a game was made for; 0 is no
// limit. The same steps as settings_store.h's kSpeedLimitKeys (eden_services.cpp checks).
inline constexpr int kSpeedLimitPercents[] = {100, 150, 200, 300, 0};

struct Preferences
{
    bool hud = true;
    int volume = 100; // game volume, 0-100
    bool mute = false;
    bool detailed_logging = false;
    bool immediate_logs = false; // every log line written as it comes; from the next start
    int renderer = 1; // 0 OpenGL, 1 Vulkan
    int resolution = 2;
    int filter = 0;
    int astc = 0; // ASTC textures: 0 kept compressed, 1 full quality (four times the memory)
    int refresh = 0; // the output while a game runs: 0 60 Hz, 1 120 Hz
    int output = 0;  // the size of the picture, menu and games: 0 1080p, 1 1440p, 2 2160p
    // Lossless Scaling frame generation (Vulkan only): between a game's own frames, show
    // frames generated from them, up to the output's rate.
    bool frame_gen = false;
    int frame_gen_method = 0;      // 0 Lossless Scaling, 1 MihawkGen
    int frame_gen_target = 0;      // index into kFrameGenTargetKeys: 0 auto, then 60/90/120/144/240
    int frame_gen_multiplier = 0;  // index into kFrameGenMultiplierKeys: 2x, 3x, 4x
    int post_processing = 0;       // index into Services::post_processing_labels: 0 off, then a preset
    bool vibration = true;
    int vibration_strength = 100; // percent of what a game asks for: 25, 50, 75 or 100
    int language = 0;
    int menu_volume = 70; // launcher sounds, 0-100
    std::string theme = "nightly"; // the launcher's look (theme.hpp); one this build lacks reads as the first
    std::string accent;           // Settings > Colour: one of the theme's accent presets ("": its own colours)
    // Accessibility: how the launcher itself is shown (theme.hpp, Look).
    bool large_text = false;
    bool high_contrast = false;
    bool reduce_motion = false;
    // Performance: speed against accuracy, for every game.
    bool block_list = false;    // compile the code of earlier sessions ahead
    bool async_shaders = false; // draw before a new shader is ready
    bool fast_gpu = false;      // the emulator's lowest GPU accuracy
    bool unsafe_cpu = false;    // inexact floating-point shortcuts
    bool unsafe_dma = false;    // unsafe DMA accuracy
    bool reactive_flushing = true;  // off is faster; some effects break
    bool skip_invalidation = false; // fewer invalidations of what the GPU caches hold
    bool compact_memory = false;    // the game's memory given back 16 KiB at a time where it is empty
    // How much memory a game's console is told it has (settings_store.h's kMemoryLayoutKeys): an
    // index into them, and the memory a mod that keeps a heap of its own asks the kernel for.
    int memory_layout = 0;
    // How fast a game may run: an index into kSpeedLimitPercents (0 is 100%, the console's own pace).
    int speed_limit = 0;
    ButtonMapping mapping = kDefaultMapping; // Settings > Controls > Button mapping
    // Settings > Video: the overlay's chip (the same values Eden::Preferences keeps).
    int hud_size = 0;   // 0 regular, 1 medium, 2 large
    int hud_corner = 0; // 0 top left, 1 top right, 2 bottom left, 3 bottom right
    bool hud_colors = true;  // the line in its inks rather than one
    // What the overlay's line may say, bit by bit (hud.h's kHudField*): the pieces the user has
    // chosen to show. All of them by default (kHudFieldDefault): the game's own resolution (bit 9),
    // the frame-time window (10), memory pressure (11) and shader building (12) with the rest.
    int hud_fields = 0x1eff;
    // Which face button presses each core menu action (Settings > Controls > Menu keybinds).
    MenuBinding menu_bind = kDefaultMenuBinding;
    // Settings > Appearance > Wallpaper: the image file's name in the wallpapers folder ("" when
    // the theme's own art shows).
    std::string wallpaper;
    // Settings > Diagnostics: the dialog (or notification) at the start when homebrew.page lists a
    // newer release. Off, the check still runs and About names the newer version.
    bool update_notices = true;
    // The card naming the community's Discord server was closed (community.cpp): it shows once,
    // at a start of the app. About names the server whatever this says.
    bool community_seen = false;
    // Settings > Diagnostics: the update offer includes test builds (GitHub pre-releases) of this
    // version's line. Off by default; applies the next time the app opens.
    bool test_builds = false;
};

// What one game does differently from Settings (Library > Game settings). Each value is -1 while
// the game follows Settings; switches are 0 off, 1 on.
struct GameSettings
{
    int renderer = -1;   // 0 OpenGL, 1 Vulkan
    int resolution = -1; // index into Services::resolution_labels
    int filter = -1;     // index into Services::filter_labels
    int astc = -1;       // index into Services::astc_labels
    int refresh = -1;    // 0 60 Hz, 1 120 Hz
    int hud = -1;        // FPS overlay
    int hud_size = -1;   // the overlay's chip: 0 regular, 1 large
    int hud_corner = -1; // 0 top left, 1 top right, 2 bottom left, 3 bottom right
    int frame_gen = -1;  // Lossless Scaling frame generation (Vulkan only)
    int frame_gen_method = -1;      // 0 Lossless Scaling, 1 MihawkGen
    int frame_gen_target = -1;      // index into kFrameGenTargetKeys
    int frame_gen_multiplier = -1;  // index into kFrameGenMultiplierKeys
    int post_processing = -1;       // index into Services::post_processing_labels (0 off)
    int volume = -1;     // game volume, 0-100
    int mute = -1;
    int vibration = -1;
    int language = -1;   // index into Services::language_labels
    int controller = -1; // 0 Pro Controller, 1 handheld, 2 two Joy-Cons, 3 left Joy-Con, 4 right Joy-Con
    bool own_mapping = false; // the game has a button mapping of its own
    ButtonMapping mapping = kDefaultMapping;
    // The Performance switches, in the order of Preferences: block list, async shaders, fast GPU,
    // unsafe CPU, unsafe DMA, reactive flushing, skip invalidation, compact memory.
    std::array<int, 8> performance{-1, -1, -1, -1, -1, -1, -1, -1};
    int64_t rng_seed = -1;
    int speed_limit = -1; // index into kSpeedLimitPercents
    int memory_layout = -1; // index into the memory layouts (4, 6, 8 GiB): Performance > Memory
};

// One cheat of a mod that lists several: each is chosen on its own.
struct Cheat
{
    std::string name;     // as its file names it
    bool enabled = false; // chosen: runs when its mod is on
};

// A mod of one game, from its mods folder.
struct Mod
{
    std::string name;    // its folder's name
    std::string kind;    // what it is made of: "Patch", "Files", "Cheats"
    bool enabled = true; // used when the game starts
    std::vector<Cheat> cheats; // its cheats when it lists several; empty for a single one
    // Cheats and nothing else: the Cheats list has it (Services::cheats), not the Mods list.
    bool cheats_only = false;
};

// One cheat of a game as the Cheats list has it, whichever file it came from: a mod's cheats
// folder, a loose cheat file, or the game's cheats folder.
struct GameCheat
{
    std::string mod;      // the mod it comes from, as Services::set_cheat_enabled names it
    std::string name;     // shown
    bool enabled = false; // runs when the game starts (with the game's Cheats switch on)
};

// Where a save to import was found, in the game files folder.
enum class SaveSource : std::uint8_t
{
    none,
    folder,  // save-import/<title ID>/, copied by hand
    ryujinx, // ryujinx/, a Ryujinx data folder
};

// What a folder holds, for Settings > Game files. Counts are -1 without the subfolder.
struct FolderInfo
{
    bool keys = false;
    int firmware = -1;
    int games = -1;
};

struct SystemSetupFolder
{
    std::string path;
    bool readable = false;
};
struct SystemSetup
{
    bool engine_available = false;
    bool firmware_problem = false;
    std::string firmware;
    std::string storage_problem;
    std::vector<SystemSetupFolder> folders;
};

class Services
{
  public:
    virtual ~Services() = default;

    // ---- home ----
    virtual Home home() = 0;
    virtual std::string clock() = 0;   // "14:05"
    // The players (bit 0 is player 1) whose controller is connected right now.
    virtual unsigned controllers()
    {
        return 1u;
    }
    // A short vibration of the controller at `percent` of full strength: what the strength
    // being set in Settings > Controls feels like.
    virtual void vibration_pulse(int percent)
    {
        (void)percent;
    }
    virtual std::string version() = 0; // "v1.000.040"
    // A newer release than this one is listed (asked once per launch): handed over once, when the
    // answer has come.
    virtual bool take_update(UpdateOffer *)
    {
        return false;
    }
    // Where the check asks, as the update texts name it: homebrew.page, or GitHub for a build that
    // asks a GitHub repository's releases instead (EDEN_UPDATE_REPOSITORY).
    virtual std::string update_source()
    {
        return "homebrew.page";
    }
    // Installing it (the offer must be installable): begin downloading and unpacking it beside the
    // app (false: it could not begin), where that is, stop it (nothing is changed before
    // apply_update), and once it is ready the go-ahead (true: the app must close now; its files
    // are replaced once it has). finish_update after a cancel or a failure.
    virtual bool start_update()
    {
        return false;
    }
    virtual UpdateStatus update_status()
    {
        return {};
    }
    virtual void cancel_update()
    {
    }
    virtual bool apply_update()
    {
        return false;
    }
    virtual void finish_update()
    {
    }

    // ---- library ----
    virtual std::vector<Game> games() = 0; // reads every game file: slow
    // Zero leaves the usual startup and explicit library refreshes in charge.
    virtual std::chrono::seconds library_refresh_interval() { return {}; }
    // The value the launcher hands back to start a game.
    virtual std::string game_path(const std::string &file) = 0;
    // Whether a game's file is still in the game files folder (one look at the file, no reading).
    virtual bool game_exists(const std::string &)
    {
        return true;
    }
    virtual bool docked(std::uint64_t title_id) = 0;
    virtual bool set_docked(std::uint64_t title_id, bool docked) = 0;
    virtual GameSettings game_settings(std::uint64_t title_id) = 0;
    virtual bool set_game_settings(std::uint64_t title_id, const GameSettings &settings) = 0;

    // ---- settings ----
    virtual Preferences preferences() = 0;
    virtual bool set_preferences(const Preferences &preferences) = 0;
    virtual const std::vector<std::string> &resolution_labels() = 0; // "1x (native)"
    virtual const std::vector<std::string> &resolution_keys() = 0;   // "1x"
    virtual const std::vector<std::string> &filter_labels() = 0;
    virtual const std::vector<std::string> &astc_labels() = 0; // "Compressed", "Full quality"
    // Post-processing: "Off", then the presets the console has (Eden's bundled ones and the .fxp
    // files in post_presets), by name. Read again each time the settings are read.
    virtual const std::vector<std::string> &post_processing_labels()
    {
        static const std::vector<std::string> off{"Off"};
        return off;
    }
    // How many of those the general settings offer: "Off" and the shared presets. A game's own
    // presets (its game folder's reshade/) come after them, in its settings only.
    virtual int post_processing_shared()
    {
        return static_cast<int>(post_processing_labels().size());
    }
    // Frame generation: 0 this build has none (its settings are not shown), 1 the user's
    // Lossless.dll is missing (they are shown greyed out), 2 ready.
    virtual int frame_gen_state()
    {
        return 0;
    }
    // MihawkGen neural frame generation: 0 not compiled, 1 weights missing, 2 ready.
    virtual int mihawkgen_state()
    {
        return 0;
    }
    virtual const std::vector<std::string> &language_labels() = 0;
    virtual std::string language_region(int language) = 0;
    virtual std::string setup_details() = 0;
    virtual std::string crash_reports_folder() { return {}; }

    // ---- wallpaper: an image behind the launcher's screens (Settings > Appearance) ----
    // The image file names in the wallpapers folders, each once, sorted; the folders, in the order
    // a name is looked for (headless/wallpapers.h: the game files folder's wallpapers/, then the
    // data folder's; empty when this build has no folder to put wallpapers in); and the file a
    // name is read from (empty when no folder has it).
    virtual std::vector<std::string> wallpapers()
    {
        return {};
    }
    virtual std::vector<std::string> wallpaper_folders()
    {
        return {};
    }
    virtual std::string wallpaper_file(const std::string &name)
    {
        const std::vector<std::string> folders = wallpaper_folders();
        return folders.empty() || name.empty() ? std::string{} : folders.front() + "/" + name;
    }
    virtual std::vector<CoverEntry> cover_locations(const Game&) { return {}; }
    virtual CoverFolder cover_folder(const std::string&, const std::atomic<bool>&) { return {{}, "Cover browsing is unavailable.", false}; }
    virtual CoverChange cover_selection(const std::string&) { return {}; }
    // An empty source restores the automatic cover. The source image is read only.
    virtual CoverChange change_cover(const std::string&, const std::string&, const std::atomic<bool>&) {
        return {false, {}, "Cover changes are unavailable.", false};
    }

    // ---- game files ----
    // The subfolder names of a folder; false when it cannot be opened.
    virtual bool folders(const std::string &directory, std::vector<std::string> *names) = 0;
    virtual FolderInfo folder_info(const std::string &directory) = 0;
    virtual std::string files_folder() = 0;       // in use by this process
    virtual std::string saved_files_folder() = 0; // used from the next start; empty when none
    virtual std::string default_files_folder() = 0;
    virtual bool set_files_folder(const std::string &directory) = 0;
    // Where roms/ and updates/ are: the game files folder unless the settings file keeps the
    // games apart ("games_folder").
    virtual std::string games_folder() { return files_folder(); }
    virtual int filesystem_access() = 0; // 0: the whole filesystem
    virtual SystemSetup system_setup(Nightshade::Systems::System) { return {}; }
    virtual bool phone_transfer_available() { return false; }
    virtual PhoneTransferSession start_phone_transfer(Nightshade::Systems::System, const std::string&) { return {}; }
    virtual bool phone_save_transfer_available(Nightshade::Systems::System) { return false; }
    virtual PhoneTransferSession start_phone_save_transfer(const std::string&, bool) { return {}; }
    virtual bool phone_save_import_ready() { return false; }
    virtual std::pair<bool, std::string> apply_phone_save_import() { return {}; }
    virtual void stop_phone_transfer() {}
    virtual std::vector<Nightshade::Systems::Root> managed_game_folders(Nightshade::Systems::System) { return {}; }
    virtual Nightshade::Systems::DiscoveryResult discover_game_folders(
        Nightshade::Systems::System, const std::string&, const std::atomic<bool>&) {
        return {{}, "Game folder discovery is unavailable.", false};
    }
    virtual bool change_game_folder(Nightshade::Systems::System, const std::string&, bool, std::string& error) {
        error = "Game folders cannot be changed in this launcher.";
        return false;
    }

    // ---- save transfer: a game's save in from, or out to, a folder (not in every build) ----
    // ---- profiles: who is playing ----
    // Each profile keeps its own save data and its own recently played games. Empty: this build
    // has none to choose from.
    virtual std::vector<Profile> profiles()
    {
        return {};
    }
    // The profile games start with from now on.
    virtual std::string profile_key(int index) {
        const auto list=profiles();
        return index>=0 && index<static_cast<int>(list.size()) ? std::to_string(index)+":"+list[index].name : std::string{};
    }
    virtual bool choose_profile(int)
    {
        return false;
    }
    // A new profile, named by itself; its place in the list, or -1 (eight is the most).
    virtual int add_profile()
    {
        return -1;
    }
    // The next (step 1) or the one before (step -1) of the names a profile can take: the PS5
    // users signed in, then "Player 1" to "Player 8".
    virtual bool rename_profile(int, int)
    {
        return false;
    }
    // Takes a profile off the list; its save data stays on the console. Not the one playing.
    virtual bool remove_profile(int)
    {
        return false;
    }

    virtual bool save_transfer_available()
    {
        return false;
    }
    // What there is to import for the game.
    virtual SaveSource save_import_source(std::uint64_t)
    {
        return SaveSource::none;
    }
    // Each returns whether it was done, with what to tell the player in message.
    virtual bool save_import(std::uint64_t, std::string *)
    {
        return false;
    }
    virtual bool save_export(std::uint64_t, std::string *)
    {
        return false;
    }

    // ---- mods and cheats: patches, replacement files and cheats the player added for a game ----
    virtual std::vector<Mod> mods(std::uint64_t)
    {
        return {};
    }
    virtual bool set_mod_enabled(std::uint64_t, const std::string &, bool)
    {
        return false;
    }
    // One cheat of a mod (GameCheat::mod and GameCheat::name). Choosing one of a group (two frame
    // rates) takes the other out: the list is read again afterwards. A mod of one cheat alone is
    // switched as a whole.
    virtual bool set_cheat_enabled(std::uint64_t, const std::string &, const std::string &, bool)
    {
        return false;
    }
    // Every cheat of a game, for its Cheats list. By default: those of mods() that list several.
    virtual std::vector<GameCheat> cheats(std::uint64_t title_id)
    {
        std::vector<GameCheat> result;
        for (const Mod &mod : mods(title_id))
            for (const Cheat &cheat : mod.cheats)
                result.push_back({mod.name, cheat.name, cheat.enabled});
        return result;
    }
    // One switch for all of a game's cheats, apart from the Mods switch, on unless turned off.
    // The cheats keep their own switches behind it.
    virtual bool cheats_enabled(std::uint64_t)
    {
        return true;
    }
    virtual bool set_cheats_enabled(std::uint64_t, bool)
    {
        return false;
    }
    // Where a game's cheat files go, as the player would write it.
    virtual std::string cheats_folder(std::uint64_t)
    {
        return {};
    }
    // One switch for all of a game's mods (the Library's Mods switch), on unless turned off. The
    // mods keep their own switches behind it.
    virtual bool mods_enabled(std::uint64_t)
    {
        return true;
    }
    virtual bool set_mods_enabled(std::uint64_t, bool)
    {
        return false;
    }
    // Where a game's mods go, as the player would write it: "roms/<game>/mods/".
    virtual std::string mods_folder(std::uint64_t)
    {
        return {};
    }
    // Makes that folder; false when it cannot be made.
    virtual bool make_mods_folder(std::uint64_t)
    {
        return false;
    }

    // ---- download sources: games on the network, downloaded to the games folder when wanted ----
    virtual Sources sources()
    {
        return {};
    }
    // Reads every source's game list again.
    virtual void refresh_sources()
    {
    }
    // Puts a game in the download queue, from one of its sources (an index into Game::sources):
    // first (to play it as soon as it is there) or last; a failed one is tried again. False when
    // the source no longer has it.
    virtual bool download(const Game &, int, bool)
    {
        return false;
    }
    // Takes a game (Game::key) out of the queue and deletes what it had downloaded.
    virtual bool cancel_download(const std::string &)
    {
        return false;
    }
    // The queue, in order.
    virtual std::vector<Download> downloads()
    {
        return {};
    }
    // Deletes a game that a source has from the console (Game::sources): its file and all of its
    // updates and DLC in updates/. Its save data and settings stay. Says what was done in message.
    virtual bool delete_game(const Game &, std::string *)
    {
        return false;
    }

    // ---- save sync: a game's save data in step with the profile's save store ----
    // Whether the profile playing syncs the game's save data before it starts and after it ended.
    virtual bool save_sync_wanted(const std::string &)
    {
        return false;
    }
    // Syncs a game's save data (its file in roms/), on a thread of its own; save_sync() tells how
    // it goes. before: the game is about to start (else: it ended, the menu is back).
    virtual void start_save_sync(const std::string &, bool)
    {
    }
    virtual SaveSync save_sync()
    {
        return {};
    }
    // The player's choice in a conflict.
    virtual void choose_save_data(SaveChoice)
    {
    }
    // What the last sync came to was shown: save_sync() is idle again.
    virtual void end_save_sync()
    {
    }
    // The player does not wait for the sync before a game: it stops, changing nothing more.
    virtual void stop_save_sync()
    {
    }
    // A game starts: once the menu is back, its save data is synced after it (start_save_sync,
    // not before), and on later starts until that worked.
    virtual void will_play(const std::string &)
    {
    }

    // ---- Settings > Save sync: profiles linked with a server ----
    virtual SaveSyncSetup save_sync_setup()
    {
        return {};
    }
    // The servers a profile can be paired with, in the order of sources.json.
    virtual std::vector<PairServer> pair_servers()
    {
        return {};
    }
    // Pairs a profile (an index into save_sync_setup().profiles) with a server (into
    // pair_servers()), on a thread of its own; pairing() tells how it goes. False when it cannot
    // start (one runs already).
    virtual bool start_pairing(int, int)
    {
        return false;
    }
    virtual PairingStatus pairing()
    {
        return {};
    }
    // Stops a pairing that waits, or forgets the end of one: pairing() is idle again.
    virtual void cancel_pairing()
    {
    }
    // Takes a profile's server out of save-sync.json: its save data stays on the console and on
    // the server.
    virtual bool unlink_profile(int)
    {
        return false;
    }

    virtual Eden::Multiplayer::Snapshot room_status() { return {}; }
    virtual Eden::Multiplayer::RoomDirectory public_rooms(const std::atomic<bool>&)
    { return {{}, "Public rooms are unavailable."}; }
    virtual Eden::Multiplayer::Connection room_connection() { return {}; }
    virtual bool connect_room(const Eden::Multiplayer::Connection&) { return false; }
    // Joins a room from the public directory. The saved private room stays as it is; only the
    // nickname is shared between the two.
    virtual bool connect_public_room(const Eden::Multiplayer::Connection&) { return false; }
    // Keeps what was typed across restarts: the whole private room form, or only the nickname.
    virtual void remember_room(const Eden::Multiplayer::Connection&, bool /*private_room*/) {}
    virtual void leave_room() {}
    virtual std::optional<std::string> room_text(int, const std::string&, const std::atomic<bool>&)
    { return std::nullopt; }
    // Asks for a game's RNG seed on the system keyboard (digits only), starting from the seed it
    // has (-1: none). The seed typed; -1 when what was typed is not a seed (0 to 4294967295);
    // nothing when the keyboard was cancelled. Throws when the keyboard cannot be opened.
    virtual std::optional<std::int64_t> ask_seed(std::int64_t /*current*/, const std::atomic<bool>& /*stop*/)
    { return std::nullopt; }
    // Asks for what to look for in the Library on the system keyboard (Nightshade's layout),
    // starting from what it looks for now. Nothing when the keyboard was cancelled; throws when it
    // cannot be opened.
    virtual std::optional<std::string> ask_search(const std::string& /*current*/, const std::atomic<bool>& /*stop*/)
    { return std::nullopt; }
    // The games marked as favorites (their files in the games folder), and marking one: the
    // Library's Favorites filter (Nightshade's layout). Kept in the config folder's favorites.json.
    virtual std::vector<std::string> favorites() { return {}; }
    virtual bool set_favorite(const std::string& /*file*/, bool /*favorite*/) { return false; }
    virtual std::optional<std::vector<Nightshade::Collections::Group>> collections() { return std::nullopt; }
    virtual Nightshade::Collections::Result create_collection(const std::string&, const std::string&)
    { return Nightshade::Collections::Result::unavailable; }
    virtual Nightshade::Collections::Result set_collection_membership(const std::string&, const std::string&, bool)
    { return Nightshade::Collections::Result::unavailable; }
    virtual std::optional<std::string> ask_collection_name(const std::atomic<bool>&) { return std::nullopt; }
    virtual bool can_launch_game() { return true; }
    virtual std::string game_launch_problem(const std::string&) { return {}; }
    // Settings need an available file/core, but must remain reachable without launch firmware.
    virtual std::string system_settings_problem(const std::string& file) { return game_launch_problem(file); }
    // Safe Launch: the next start of this game (title ID) runs once with conservative settings and
    // its mods and cheats off; nothing saved changes (settings_store.h, SafeLaunch). 0 takes it back.
    virtual void arm_safe_launch(std::uint64_t title_id, const std::string&)
    {
        (void)title_id;
    }

    // ---- Settings > Apps: Nightshade's own apps (pe/ui/apps_list.hpp, headless/apps.h) ----
    // Each app of kApps in its order, as last looked at: where it is, and its newest release once
    // GitHub has answered. refresh_apps looks again, and with `releases` asks GitHub again too.
    virtual std::vector<AppState> apps()
    {
        return {};
    }
    virtual void refresh_apps(bool releases)
    {
        (void)releases;
    }
    // Installs an app's offered release, new or over the one installed (false: it could not
    // begin, and reason says why, in English); how that goes; stop it (nothing changes until its
    // files are put in place); and once it has ended, before the next one.
    virtual bool install_app(int, std::string *)
    {
        return false;
    }
    virtual AppJob app_job()
    {
        return {};
    }
    virtual void cancel_app()
    {
    }
    virtual void finish_app()
    {
    }
    // Opens an installed app: the launch payload waits for this app to close, then opens it.
    // AppOpen::closing: close now. Otherwise nothing happened, and reason says why (English).
    // It takes a moment: the launcher calls it from a thread of its own.
    virtual AppOpen open_app(int, std::string *)
    {
        return AppOpen::no_loader;
    }

    // ---- Settings > Diagnostics > Back up to USB (headless/backup.h) ----
    // Looks for the USB drives and measures what a backup copies, on a thread of its own; backs
    // up to one of backup_status().drives (false: it could not begin, and reason says why, in
    // English); how that goes; stops it (what it wrote is removed); and once it has ended, before
    // the next.
    virtual void refresh_backup()
    {
    }
    virtual BackupStatus backup_status()
    {
        return {};
    }
    virtual bool start_backup(int, std::string *)
    {
        return false;
    }
    virtual void cancel_backup()
    {
    }
    virtual void finish_backup()
    {
    }

    // ---- images ----
    virtual std::string launch_cover(const std::string&, const std::string& listed) { return listed; }
    virtual std::string ready_cover(const std::string& reference) { return reference; }
    virtual bool load_image(const std::string &path, gfx::Image *image) = 0;
};

} // namespace pe::ui
