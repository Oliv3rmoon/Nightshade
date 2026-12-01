// ProsperoEden - The launcher: home, library, settings and their dialogs.
// Copyright (C) 2026 BlackBearReloaded
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "pe/audio/sounds.hpp"
#include "pe/ui/qr_code.hpp"
#include "pe/ui/widgets.hpp"

#include <array>
#include <future>
#include <string>
#include <vector>
#include <utility>
#include <unordered_map>

namespace pe::ui
{

// Nightshade: Oliv3rmoon's own release of ProsperoEden (github.com/Oliv3rmoon/Nightshade), built
// on the official one with his fixes and features. The home screen names it beside the version, the About
// screen says who made it and where to reach them. Plain text (not tr()): a name and two
// addresses, the same in every language.
inline constexpr const char* kBuildLabel = "Nightshade";
inline constexpr const char* kBuildCredit =
    "Nightshade by Oliv3rmoon  /  discord.gg/pSqgRU3YP9  /  buymeacoffee.com/oliv3rmoon";

// Nightshade's Settings (Theme::showcase): the panel beside the categories, and how a dialog's own
// place (around the screen's middle) is moved into it and drawn a little larger there.
inline constexpr Rect kShowcasePanel{776.0f, 168.0f, 1092.0f, 782.0f};
inline constexpr float kDockScale = 1.06f;
inline constexpr float kDockX = kShowcasePanel.x + kShowcasePanel.w * 0.5f - 960.0f;
inline constexpr float kDockY = kShowcasePanel.y + kShowcasePanel.h * 0.5f - 540.0f;
// Where Nightshade's top bar has its mark (showcase.cpp; the opening flies the mark there).
inline constexpr Rect kShowcaseMark{48.0f, 20.0f, 88.0f, 88.0f};

// Every screen of the launcher as one state machine. The frontend feeds it
// pressed buttons and frame time, draws its list and plays its cues; it ends
// when a game is chosen (and the closing animation has run).
class Launcher
{
  public:
    // first_start: the app just opened (false after returning from a game).
    Launcher(Services &services, Textures &textures, const Fonts &fonts, bool first_start,
             std::future<std::vector<Game>> previous_scan = {});
    ~Launcher();
    Launcher(const Launcher &) = delete;
    Launcher &operator=(const Launcher &) = delete;

    // An offer a launcher pack took before this launcher replaced it; with Update notices off it
    // is only named in About.
    void accept_update_offer(const UpdateOffer& offer) { update_=offer; update_version_=offer.version; update_test_build_=offer.test_build; notes_laid_out_=false; update_waiting_=offer.installable && prefs_.update_notices; }
    bool take_launcher_picker() { return std::exchange(launcher_picker_, false); }
    // An active runtime pack and the built-in launcher share one scan when switching.
    std::future<std::vector<Game>> take_library_scan() { return std::move(scan_); }
    void press(Key key);
    void update(float dt, float animation_dt = -1.0f);
    void draw(gfx::DrawList &list);

    // The sounds asked for since the last call.
    std::vector<audio::Cue> take_cues();
    // Launcher sound level (0-100) as set in Settings > Audio.
    int menu_volume() const
    {
        return prefs_.menu_volume;
    }
    // The size the picture is put out at, as set in Settings > Video (Preferences::output). The
    // frontend opens its display again when it changes, and then names its new font texture.
    int output() const
    {
        return prefs_.output;
    }
    void set_font_texture(std::uint32_t texture)
    {
        fonts_.texture = texture;
    }
    bool done() const
    {
        return done_;
    }
    // Empty until a game is chosen.
    const std::string &selected_game() const
    {
        return selected_game_;
    }
    const std::string &selected_cover() const { return launch_cover_; }
    bool system_settings_requested() const { return system_settings_requested_; }
    bool frame_resume_requested() const { return frame_resume_requested_; }
    bool managing_game_folders() const { return modal_ == Modal::game_folders; }
    bool game_folders_scanning() const { return folder_scan_.valid(); }
    bool library_scanning() const { return scan_.valid(); }
    std::size_t suggested_game_folders() const { return folder_mode_ == FolderMode::results ? folder_results_.folders.size() : 0; }
    bool cover_art_open() const { return modal_ == Modal::cover_art; }
    bool cover_art_busy() const { return cover_browse_task_.valid() || cover_change_task_.valid(); }
    // Where the home screen's focus is in a theme with the game panel and the grid (Nightshade's,
    // Slate's): on the recent games' column between them. For the preview's walk to the grid.
    bool home_recents_focused() const
    {
        return home_on_recents_;
    }
    // Whether the card naming the community shows (community.cpp). For the preview's checks.
    bool community_open() const
    {
        return modal_ == Modal::community;
    }
    // Nightshade's layout, for the preview's checks: the games the Library's filter and search
    // leave, the section shown, and whether the home screen's focus is on its row of covers.
    int library_shown() const
    {
        return static_cast<int>(library_view_.size());
    }
    int section_shown() const
    {
        return section();
    }
    bool home_shelf_focused() const
    {
        return home_on_grid_;
    }
    // The game the screen shows and acts on (its title ID), and where the home row's focus is.
    std::uint64_t shown_title() const
    {
        return library_.selected >= 0 && library_.selected < static_cast<int>(games_.size()) ?
                   games_[static_cast<std::size_t>(library_.selected)].title_id : 0;
    }
    int shelf_focus() const
    {
        return shelf_.selected;
    }
    float shelf_scrolled() const
    {
        return shelf_.scroll();
    }

  private:
    bool launcher_picker_ = false;
    enum class Screen : std::uint8_t
    {
        home,
        library,
        multiplayer, // rooms: the public directory, a private room, the room joined
        settings,
        files,
        language,
        about,
        continue_wall,
    };
    enum class Modal : std::uint8_t
    {
        none,
        video,
        performance,
        audio,
        controls,
        accessibility,
        diagnostics,
        game,
        mods,         // a game's mods, opened from its settings
        game_options, // one category of a game's own settings, opened from its settings
        mapping,      // the button mapping: Settings > Controls', or a game's own
        menu_mapping, // the menu's own buttons: Settings > Controls > Menu keybinds
        hud,          // the overlay's options: Settings > Video > Overlay options
        profiles,     // who is playing: Settings > Profiles
        update,       // a newer release of the app: install it or not (update.cpp)
        download,     // a game from a download source, started once it is downloaded (remote.cpp)
        source,       // which source a game is downloaded from, when several have it (remote.cpp)
        sources,      // Settings > Downloads: the download sources and the queue (remote.cpp)
        save_sync,    // a game's save data synced before it starts, or a conflict after (save_sync.cpp)
        sync_setup,   // Settings > Save sync: the profiles and their servers (pairing.cpp)
        pairing,      // a profile paired with a server by a QR code (pairing.cpp)
        appearance,   // Settings > Appearance: theme and launcher settings
        theme,        // Settings > Appearance > Theme: the launcher's look
        wallpaper,    // Settings > Appearance > Wallpaper: the image behind the screens
        accent,       // Settings > Colour: the accent preset
        cheats,       // a game's cheats, opened from its settings
        apps,         // Settings > Apps: Nightshade's own apps, got, updated and opened (apps.cpp)
        backup,       // Settings > Diagnostics > Back up to USB: the app's data to a USB drive (backup.cpp)
        quick,        // a game's Quick settings: Play, Start in safe mode, its common video settings (quick.cpp)
        community,    // the community's Discord server, named once at a start of the app (community.cpp)
        systems,      // filter the unified library by console
        system_setup, // check the selected console's engine, game folders and firmware
        game_folders, // discover and keep additional folders for a console
        system_game,  // details and actions for a game outside the Switch backend
        collections,
        cover_art,    // local custom cover browser and preview
    };
    // The update dialog's steps: the offer, installing, stopping it, closing for the helper to
    // finish, and a failure.
    enum class UpdateStage : std::uint8_t
    {
        offer,
        notes, // the release notes, opened from the offer
        working,
        cancelling,
        closing,
        failed,
    };

    // ---- shell (launcher.cpp) ----
    void cue(audio::Cue value)
    {
        cues_.push_back(value);
    }
    void open(Screen screen, bool forward);
    void open_modal(Modal modal);
    void close_modal();
    void say(const std::string &text, bool warning = false);
    // Starts a game: its save data is synced first when the profile syncs it (save_sync.cpp).
    // safe_title: the game's title ID for a start in safe mode (Safe Launch, this start only); 0 for
    // a start as its settings say.
    void launch(const std::string &file, const std::string &title, const std::string &cover,
                std::uint64_t safe_title = 0);
    // Starts it now.
    void start_game(const std::string &file, const std::string &title, const std::string &cover,
                    std::uint64_t safe_title = 0, bool resume_frame = false);
    void draw_screen(Canvas &c, Screen screen);
    // A screen's title and the line beside it, at the top; its hints at the bottom, with what the
    // menu last said (or `status`) at their right.
    void draw_frame(Canvas &c, const char *title, const char *copy);
    void draw_footer(Canvas &c, const Hint *hints, int count, std::string_view status = {});
    // The remappable menu buttons: a hint or button face that names Cross, Circle, Square or
    // Triangle shows the face button the user has bound to that action instead (shell.cpp).
    Pad translate_hint(Pad glyph) const;
    float draw_menu_hints(Canvas &c, const Hint *hints, int count, float x, float cy, Color color,
                          float max_width = 0.0f);

    // ---- the shell around every screen: the section rail, the clock (shell.cpp) ----
    static constexpr int kSections = 5; // home, library, multiplayer, settings, about
    static constexpr int kContinueSection = kSections;
    // The section the screen shown belongs to.
    int section() const;
    // Whether L1 and R1 change the section here: on a section's own screen, with no dialog open.
    bool at_section() const;
    void go_section(int section);
    // The focus goes to the rail (Left from a screen's left edge), and comes back.
    void focus_rail();
    void press_rail(Key key);
    void draw_scrims(Canvas &c);
    void draw_rail(Canvas &c);
    void draw_clock(Canvas &c);
    // How far the item at `index` of the screen being drawn has arrived, 0..1: a screen's tiles and
    // covers come one after the other when it opens (at once with reduced motion, and on the
    // screen that is leaving).
    float arrive(int index, float step = 0.025f) const;
    // The size of the picture as every language writes it: "2160p".
    static const char *output_name(int output);
    // What a game runs with, on one line: "Docked  /  2x  /  AMD FSR  /  2160p  /  120 Hz".
    std::string session_line(std::uint64_t title_id);
    std::string session_line(const GameSettings &game, bool docked);
    void draw_launch(Canvas &c);
    void draw_opening(Canvas &c);
    float opening_reveal() const;
    float opening_handover() const;
    // The notification of a newer release the app cannot install itself, at the top right for ten
    // seconds.
    void draw_update_notice(Canvas &c);
    // A result the player must see over whatever the screen shows ("Could not save settings"): a
    // card at the middle that any button closes.
    void draw_message_popup(Canvas &c);
    // quiet: a change that shows at once needs no "Saved" line.
    bool save_preferences(bool quiet = false);
    // The switches of a dialog as the preferences have them, in the order of its rows.
    std::array<bool, 8> switch_states(Modal modal) const;
    // Shows the launcher as the preferences' accessibility switches say.
    void apply_look();

    // ---- home (home.cpp) ----
    void press_home(Key key);
    void update_controllers(float dt);
    void draw_home(Canvas &c);
    void draw_home_status(Canvas &c);
    void draw_controllers(Canvas &c);
    // A game's settings from the home screen (the game to continue, or a recent one): its page
    // opens over the Library at that game, and closing it comes back to the home screen.
    void open_game_settings_from_home(const std::string &file);

    // ---- library and game settings (library.cpp) ----
    // The game list is read beside the menu: reading every game takes a moment.
    void start_scan(bool automatic = false);
    void finish_scan();
    bool automatic_scan_allowed() const;
    void poll_library_refresh(float dt);
    void apply_games(std::vector<Game> games);
    void name_home_games();
    // The home screen's content, with its game's mods counted.
    void read_home();
    // A game's mods as its list has them: how many, and how many are switched on.
    void count_mods(Game &game, const std::vector<Mod> &mods);
    // A game's mods for the Mods list and its counts: those of cheats alone are in the Cheats list.
    std::vector<Mod> game_mods(std::uint64_t title_id);
    // Games whose file left the game files folder leave the home screen and the Library.
    void check_games_present();
    bool drop_missing_games();
    // Reads a game's mods for its dialogs, and its cheats with the game's Cheats switch.
    void read_mods(Game &game);
    void read_cheats(const Game &game);
    // What a game comes with, on one line: "Update 1.2.0, 2 DLC, 2 mods"; "None" without any.
    // brief: for Game::addons_short, where the line would not fit ("v1.2.0, 2 DLC, 1/2 mods").
    static std::string addons_line(const std::string &addons, int mods, int mods_on,
                                   bool brief = false);
    // A refresh rate setting as the player reads it: 0 is "60 Hz", 1 is "120 Hz".
    static std::string hertz(int refresh);
    void enter_library();
    void press_library(Key key);
    void draw_library(Canvas &c);
    void refresh_selected_game();
    void press_game(Key key);
    void open_cover_art(const Game& game);
    void browse_cover_art(const std::string& directory);
    void press_cover_art(Key key);
    void draw_cover_art(Canvas& c, float opened);
    void poll_cover_art();
    void open_game_folders(Nightshade::Systems::System system);
    bool browse_game_folders(const std::string& directory);
    void scan_game_folders();
    void refresh_game_folders();
    void press_game_folders(Key key);
    void draw_game_folders(Canvas& c, float opened);
    bool press_phone_transfer(Key key);
    bool draw_phone_transfer(Canvas& c, float opened);
    void poll_game_folders();
    // A game's settings as a page of three parts: its kinds of setting at the left, the one chosen
    // in the middle (`middle` draws it), what it means at the right.
    void draw_game_page(Canvas &c, float open);
    void draw_mode_pane(Canvas &c, const Rect &pane);
    void draw_mods_pane(Canvas &c, const Rect &pane, bool active);
    void draw_cheats_pane(Canvas &c, const Rect &pane, bool active);
    void draw_save_pane(Canvas &c, const Rect &pane, bool removing);
    void draw_explain_pane(Canvas &c, const Rect &pane, int kind);
    // How many settings the game has of its own, over every kind.
    int game_changes() const;
    // What a row of the game settings dialog is (GameRow in library.cpp): Save data is there in
    // builds that move saves, and the deleting of a game a download source has (it comes back from there).
    int game_row(int row) const;
    // The pitch of those rows: closer when all of them are there, so that they fit.
    float game_kind_pitch() const;
    void press_mods(Key key);
    void press_cheats(Key key);

    // ---- a game's own settings by category, and the button mapping (game_options.cpp) ----
    // Categories, in the order of the game settings' rows: video, performance, audio, controls,
    // system, language.
    static constexpr int kGameOptionCategories = 6;
    void open_game_options(int category);
    void press_game_options(Key key);
    // The RNG seed is typed on the system keyboard: opens it, and takes its answer when it closes.
    void edit_seed();
    void update_game_options();
    // A category's rows in the game page's middle part; active: the focus is on them.
    void draw_option_pane(Canvas &c, const Rect &pane, int category, bool active);
    // What the focused setting of a category does, where there is something to say.
    std::string option_about(int category, int row) const;
    // What Cross does on the focused row of a game's settings: 0 nothing of its own, 1 it opens the
    // game's button mapping, 2 it opens the keyboard.
    int option_action() const;
    // What a Performance switch does (English, marked for translation).
    static const char *performance_about(int row);
    // How many of a category's settings the game has of its own.
    int game_overrides(int category) const;
    // The title ID of the game whose settings are shown (the Library's selection).
    std::uint64_t option_title() const;
    // ---- Quick settings and Safe Launch (quick.cpp) ----
    // A game's Quick settings (Modal::quick): Play, Start in safe mode, then its video profile and
    // the video settings players change most, each saved for the game at once. Options opens it on
    // a game in the Library, on the home screen and on the game's settings page. after_failure:
    // the game stopped last time (the home screen's notice): the safe start has the focus.
    void open_quick(int game, bool after_failure);
    void press_quick(Key key);
    void draw_quick(Canvas &c, float open);
    int quick_rows() const;
    // The values a video profile tier sets for a game, on one line ("1.5x, Bicubic, Compressed
    // ASTC"), and what a game's profile row says it has.
    std::string profile_summary(std::uint64_t title_id, int tier) const;
    // What the explain pane and Quick settings say of a profile row: the tier's values, Custom,
    // or Settings' profile (tier -1).
    std::string profile_about(std::uint64_t title_id, int tier) const;
    std::string profile_name(int tier) const;
    // Starts a game in safe mode: settings that start nearly anything, mods off, this start only.
    void launch_safe(const Game &game);

    // ---- profiles (profiles.cpp) ----
    void read_profiles();
    int profile_row_count() const;
    void open_profiles();
    void press_profiles(Key key);
    void draw_profiles(Canvas &c, float open);
    void open_mapping(bool for_game);
    void press_mapping(Key key);
    void draw_mapping(Canvas &c, float open);
    // The menu's own buttons, opened from Settings > Controls > Menu keybinds (game_options.cpp).
    void open_menu_mapping();
    void press_menu_mapping(Key key);
    void draw_menu_mapping(Canvas &c, float open);

    // ---- settings and its dialogs (settings.cpp) ----
    void press_settings(Key key);
    void draw_settings(Canvas &c);
    void press_dialog(Key key);
    void draw_dialog(Canvas &c, Modal modal, float open);
    int dialog_rows(Modal modal) const;
    float dialog_row_top(Modal modal, int row) const;
    // The overlay's options, opened from Settings > Video > Overlay options (settings.cpp).
    void open_hud();
    void press_hud(Key key);
    void draw_hud(Canvas &c, float open);

    // ---- a newer release of the app (update.cpp) ----
    // Takes the update check's answer when it comes, and opens the dialog once the menu is free.
    void update_offer(float dt);
    // Follows the install: progress, its speed, the ready and failed steps.
    void update_install(float dt, float animation_dt);
    void begin_update();
    void press_update(Key key);
    void draw_update(Canvas &c, float open);
    // The release notes view: opened from the offer, laid out once per text size, scrolled.
    void open_notes();
    void close_notes();
    void layout_notes(Canvas &c);
    void scroll_notes(float by);
    float notes_window() const;
    float notes_max_scroll() const;
    void draw_notes(Canvas &c, float height);

    // ---- games on download sources (remote.cpp) ----
    // Looks at the queue and the sources a few times a second: the Library reads its list again
    // when their games changed, and the game being played starts once it is there.
    void poll_sources(float dt);
    // The queue's entry of a game (Game::key); nullptr when it has none.
    const Download *download_of(const std::string &key) const;
    // What a game on its sources shows in the Library: its source (or how many), queued, its
    // share, failed.
    std::string remote_state(const Game &game, Color *color) const;
    // The cover of a game on its sources: darker, with a cloud at its bottom right.
    static void remote_cover(Canvas &c, const std::string &path, const Rect &r, float radius, float shadow = 0.0f);
    // Cross on one: downloaded first and started (the download dialog). Square: into the queue,
    // or out of it. With several sources, which one is asked first (the source dialog).
    void play_remote(const Game &game);
    void queue_remote(const Game &game);
    void choose_source(const Game &game, bool play);
    void download_from(const Game &game, int source, bool play);
    void press_choice(Key key);
    void draw_choice(Canvas &c, float open);
    void press_download(Key key);
    void draw_download(Canvas &c, float open);
    int source_row_count() const;
    void open_sources();
    void press_sources(Key key);
    void draw_sources(Canvas &c, float open);

    // ---- Settings > Apps (apps.cpp) ----
    // Where the apps are is read when Settings first shows (its tile says how many are installed),
    // their releases when the dialog first opens; a few times a second while either is shown, or
    // while an app installs, the launcher looks again. Opening an app closes Nightshade.
    void open_apps();
    void poll_apps(float dt);
    void press_apps(Key key);
    void draw_apps(Canvas &c, float open);

    // ---- Settings > Diagnostics > Back up to USB (backup.cpp) ----
    // Opening it looks for the USB drives and measures the backup; a backup shows in its drive's
    // row and runs until it ends or Circle stops it. Circle otherwise goes back to Diagnostics.
    void open_backup();
    void poll_backup(float dt);
    void press_backup(Key key);
    void draw_backup(Canvas &c, float open);

    // ---- save sync (save_sync.cpp) ----
    // Looks at the sync a few times a second: the game starts once its save data is in step, a
    // conflict opens the dialog, and the end of a sync after a game shows at the top right.
    void poll_save_sync(float dt);
    void press_save_sync(Key key);
    void draw_save_sync(Canvas &c, float open);
    void draw_save_sync_notice(Canvas &c);

    // ---- Settings > Save sync and pairing (pairing.cpp) ----
    void open_sync_setup();
    void enter_multiplayer();
    // Whether the multiplayer screen has the buttons (no dialog over it).
    bool in_multiplayer() const;
    void press_multiplayer(Key key);
    void update_multiplayer();
    void draw_multiplayer(Canvas& c);
    void refresh_public_rooms();
    void draw_public_rooms(Canvas& c, const Rect& pane);
    void draw_room_panel(Canvas& c, const Rect& pane);
    enum class RoomPage { choice, private_room, public_rooms };
    RoomPage room_page_ = RoomPage::choice;
    Eden::Multiplayer::RoomDirectory room_directory_;
    std::atomic<bool> room_directory_stop_{false};
    std::future<Eden::Multiplayer::RoomDirectory> room_directory_request_;
    bool room_directory_loaded_ = false;
    bool room_directory_refresh_ = false;
    bool room_password_join_ = false;
    Eden::Multiplayer::Connection room_connection_;
    Eden::Multiplayer::Snapshot room_status_;
    int room_row_ = 0;
    int room_edit_field_ = 0;
    std::atomic<bool> room_edit_stop_{false};
    std::future<std::optional<std::string>> room_edit_;
    // Reads the profiles' servers again (save-sync.json) while Settings shows them.
    void refresh_sync_setup(float dt);
    void press_sync_setup(Key key);
    void draw_sync_setup(Canvas &c, float open);
    void start_pairing(int profile, int server);
    void poll_pairing(float dt);
    void press_pairing(Key key);
    void draw_pairing(Canvas &c, float open);

    // ---- game files, language, about (browse.cpp) ----
    void enter_files();
    bool browse_to(const std::string &directory);
    void press_files(Key key);
    void draw_files(Canvas &c);
    void enter_language();
    void press_language(Key key);
    void draw_language(Canvas &c);
    void draw_about(Canvas &c);
    // An update text with the place the check asks in it (Services::update_source).
    std::string update_text(std::string_view text);

    // ---- Nightshade's own layout (showcase.cpp; Theme::showcase) ----
    // The top bar: the mark, the wordmark, the four tabs and the clock.
    void draw_top_bar(Canvas &c);
    // The hints at the bottom right, each after a hairline; what the menu last said (or `status`)
    // at the bottom left.
    void draw_showcase_footer(Canvas &c, const Hint *hints, int count, std::string_view status = {});
    // The selected game's art behind the home screen and the Library: darkened and blurred once when
    // the selection rests on a game (Textures::show_game_art), shaded toward the text. strength:
    // 1 on the home screen, less behind the Library's grid.
    void draw_showcase_art(Canvas &c, float strength);
    // Over Nightshade's plate (its backdrop): its flowers frame the screen while the middle, where
    // the words, the covers and the panels are, stays dark enough to read.
    void draw_showcase_veil(Canvas &c);
    // The home screen's row of covers: the recent games first, then the rest of the Library.
    void collect_shelf();
    // Puts the shelf's game in the home screen (the Library's selection follows it).
    void select_shelf();
    void press_showcase_home(Key key);
    void draw_showcase_home(Canvas &c);
    // The Library's games as the filter and the search leave them (indexes into games_).
    void filter_library();
    void open_collections(const std::string& game = {});
    void press_collections(Key key);
    void draw_collections(Canvas& c, float opened);
    int collection_row_count() const;
    bool collection_game_available() const;
    bool collection_saved(Nightshade::Collections::Result result);
    void poll_collection_name();
    void open_systems();
    void press_systems(Key key);
    void draw_systems(Canvas& c, float opened);
    void open_system_setup();
    void press_system_setup(Key key);
    void draw_system_setup(Canvas& c, float opened);
    void open_system_game(int index);
    void press_system_game(Key key);
    void draw_system_game(Canvas& c, float opened);
    // Where the Library's selection is in its grid, and the grid's scroll and highlight with it.
    void sync_showcase_grid(bool snap);
    // The games the home row and the Library's grid have the focus on, by file, before the list of
    // games changes (apply_games, drop_missing_games): the focus stays on them.
    void remember_showcase_focus();
    // Keeps the game acted on the one the screen shows: the home row's, or the grid's (update).
    void keep_showcase_selection();
    // A game's settings page over the home screen, for the game it shows.
    void open_game_page_here();
    bool is_favorite(const std::string &file) const;
    void set_favorite(const std::string &file, bool favorite);
    void poll_search();
    void press_showcase_library(Key key);
    void draw_showcase_library(Canvas &c);
    // Settings: the column of categories and the panel of the focused one. Its rows are the
    // categories and then About.
    int settings_rows() const;
    void draw_showcase_settings(Canvas &c, const std::string *summaries);
    void draw_settings_overview(Canvas &c, const Rect &panel, int category, const std::string &summary);
    // A dialog opened from Settings is drawn in that panel (draw_dialog's own place moved there).
    bool dialog_docked(Modal modal) const;
    // Multiplayer's title and state at the left, beside its panels.
    void draw_showcase_intro(Canvas &c);

    // ---- the community (community.cpp) ----
    // The card that names the community's Discord server (Modal::community): its name, its
    // address and a QR code that opens it. It opens by itself once, at a start of the app when the
    // home screen is free; any button closes it, and it never shows again
    // (Preferences::community_seen). About names the server always (draw_about).
    void offer_community();
    void press_community(Key key);
    void draw_community(Canvas &c, float open);

    Services &services_;
    Textures &textures_;
    Fonts fonts_;
    Backdrop backdrop_;
    std::vector<audio::Cue> cues_;
    float time_ = 0.0f;
    float clock_wait_ = 0.0f;
    float presence_wait_ = 0.0f; // time since the shown games' files were last looked at
    std::string update_version_;       // the newer release being announced
    bool update_test_build_ = false;   // ... is a test build (the notification says so)
    float update_notice_left_ = 0.0f;  // seconds its notification still shows
    tween::Spring update_notice_in_;   // 0 away .. 1 in place
    // The update dialog.
    UpdateOffer update_;
    bool update_waiting_ = false;      // an offer waits for the menu to be free
    UpdateStage update_stage_ = UpdateStage::offer;
    float update_stage_time_ = 0.0f;   // seconds in this step
    int update_choice_ = 0;            // 0: the first button, 1: the second
    tween::Spring update_choice_x_;    // the highlight between the two buttons
    tween::Spring update_height_;      // the panel's height: shorter while it works
    UpdateStatus update_status_;
    tween::Spring update_fraction_;    // the shown share done, 0..1
    float update_spin_ = 0.0f;         // the waiting arc's turn
    float update_rate_ = 0.0f;         // bytes per second, smoothed
    std::uint64_t update_rate_done_ = 0;
    float update_rate_wait_ = 0.0f;
    // The release notes, laid out: one entry per drawn line, and the boxes behind callouts.
    struct NoteLine
    {
        std::string text;
        float y = 0.0f;      // from the top of the text
        float height = 0.0f; // the line's pitch
        float size = 0.0f;
        Color color{};
        float indent = 0.0f;
        bool bullet = false; // the first line of a list item
    };
    struct NoteBox
    {
        float top = 0.0f;
        float bottom = 0.0f;
        bool warning = false;
    };
    std::vector<NoteLine> notes_lines_;
    std::vector<NoteBox> notes_boxes_;
    float notes_height_ = 0.0f;   // the whole text's height
    bool notes_laid_out_ = false;
    bool notes_large_ = false;    // laid out for Larger text
    float notes_target_ = 0.0f;   // where the scroll is going
    tween::Spring notes_scroll_;  // where it is
    tween::Spring notes_bounce_;  // the give at either end
    std::string clock_;
    std::string version_;

    // navigation
    Screen screen_ = Screen::home;
    Screen leaving_ = Screen::home;
    tween::Timer transition_;
    bool forward_ = true;
    Modal modal_ = Modal::none;
    Modal modal_shown_ = Modal::none; // still drawn while it closes
    tween::Spring modal_open_;
    tween::Spring dim_;   // darkness over the art behind full screens
    float press_ = 0.0f;  // 1 at a confirm, then decays: the focused item dips
    std::string message_; // the last result ("Saved..."), shown where the screen has room
    bool message_warning_ = false;
    float message_age_ = 0.0f;
    // A warning's result ("Could not save settings"), a card at the middle any button closes.
    std::string popup_;

    // launching a game
    std::string selected_game_;
    Modal cover_return_ = Modal::none;
    Game cover_game_;
    std::vector<CoverEntry> cover_entries_;
    std::string cover_directory_, cover_preview_, cover_notice_;
    int cover_row_ = 0;
    bool cover_custom_ = false, cover_reset_armed_ = false;
    std::atomic<bool> cover_stop_{false};
    std::future<CoverFolder> cover_browse_task_;
    std::future<CoverChange> cover_change_task_;
    std::unordered_map<std::string, std::string> cover_changes_;
    bool system_settings_requested_ = false;
    bool frame_resume_requested_ = false;
    std::string launch_title_;
    std::string launch_cover_;
    bool launch_safe_ = false; // the game starting runs in safe mode
    tween::Timer launch_;
    Rect launch_from_{790.0f, 250.0f, 340.0f, 340.0f}; // where its cover was when it was started
    bool done_ = false;

    // home: 0 the main action, 1 game settings, 2-5 recent, 6 view all
    Home home_;
    // The controllers connected now (bit 0 is player 1), and how lit each one's icon is.
    unsigned controllers_ = 0;
    bool controllers_known_ = false;
    std::array<tween::Spring, 4> controller_lit_{};
    std::array<float, 4> controller_pop_{}; // 1 when a controller appears, then decays
    int home_focus_ = 0;
    bool home_on_grid_ = false;
    // Nightshade's and Slate's home screen: the recent games, a column of covers between the game's
    // panel and the grid (indexes into games_), and the one focused there.
    std::vector<int> home_recent_games_;
    bool home_on_recents_ = false;
    int home_recent_ = 0;
    int home_grid_keep_ = -1; // the grid's own selection while the column has the focus
    tween::Spring home_recent_y_;
    void collect_home_recents();
    std::array<tween::Spring, 12> home_springs_{};
    float intro_ = 0.0f;
    bool first_start_ = true;
    // The opening, when the app has just been started and the launch picture is there: that
    // picture, the mark over it, then the menu as the picture leaves (draw_opening).
    bool opening_on_ = false;
    float opening_ = 0.0f; // seconds since it began
    std::string home_session_;        // what the home screen's game runs with (session_line)
    bool home_docked_ = true;         // ... and whether that is docked

    // the rail
    float screen_time_ = 10.0f;   // seconds since the screen shown was opened
    bool drawing_shown_ = true;   // the screen being drawn is the one shown (not the one leaving)
    bool rail_focus_ = false;
    int rail_index_ = 0;
    tween::Spring rail_open_;                           // 0 icons only .. 1 with their names
    std::array<tween::Spring, kSections> rail_springs_{}; // the highlight on each section
    std::array<tween::Spring, kSections + 1> rail_active_{}; // which section or Continue is shown

    // library
    std::vector<Game> games_;
    std::future<std::vector<Game>> scan_; // the list being read
    bool library_refresh_pending_ = false;
    bool scan_automatic_ = false;
    float library_scan_age_ = 0.0f;
    bool games_loaded_ = false;
    ListView library_;
    bool selected_docked_ = true;
    tween::Spring mode_;   // 0 docked .. 1 handheld
    tween::Spring mods_switch_; // the selected game's Mods switch: 0 off .. 1 on
    tween::Spring detail_; // the details fade in after the selection moves
    // The Library's covers: four to a row, the rows scrolling; the highlight glides between them.
    ListView grid_rows_;
    tween::Spring grid_x_;
    tween::Spring grid_y_;
    void sync_grid(bool snap);
    // What the selected game has of its own is read once the selection rests on it.
    void read_selected_details();
    bool selected_read_ = true;
    int selected_changes_ = 0;       // how many settings the selected game has of its own
    std::string selected_session_;   // what it runs with (session_line)
    int selected_refresh_ = -1;      // its own refresh rate (GameSettings::refresh), -1: Settings' one
    bool game_from_home_ = false;    // its settings were opened from the home screen: back goes there
    tween::Spring pane_;             // the game page's focus: 0 on the kinds, 1 on the rows

    // settings and dialogs
    Preferences prefs_;
    ListView settings_;
    std::array<tween::Spring, 16> settings_springs_{}; // the highlight on each tile (and About's row)
    tween::Spring section_;
    int option_ = 0;
    tween::Spring option_cursor_; // highlight position in pixels
    std::array<tween::Spring, 8> switches_{};
    ListView video_rows_; // the Video dialog's rows (more than it shows)
    ListView hud_rows_;   // the overlay's options (Modal::hud, more than it shows)
    ListView performance_rows_; // the Performance dialog's rows (more than it shows)
    ListView controls_rows_;    // the Controls dialog's rows (more than it shows)
    ListView accent_rows_;      // the Colour dialog's rows (more than it shows)
    ListView wallpaper_rows_;   // the Wallpaper dialog's rows (more than it shows)
    ListView diagnostics_rows_; // the Diagnostics dialog's rows (more than it shows)
    // The images in the wallpapers folders, as the Wallpaper dialog lists them (settings.cpp).
    std::vector<std::string> wallpaper_files_;
    // The file the chosen wallpaper is read from (Services::wallpaper_file), looked for again when
    // the choice changes or the Wallpaper dialog reads the folders, not every frame.
    std::string wallpaper_name_;
    std::string wallpaper_path_;
    bool wallpaper_looked_ = false;
    GameSettings game_settings_;
    bool game_docked_ = true;
    SaveSource import_source_ = SaveSource::none; // what Save data could import for the game
    bool import_armed_ = false;                   // Cross was pressed once: the next one imports
    bool delete_armed_ = false;                   // the same before a game is deleted
    ListView game_rows_;                          // the game dialog's rows (more than it shows)
    std::vector<Mod> mods_;                       // the game's mods, read when its dialog opens
    ListView mod_rows_;
    // The game's cheats and its Cheats switch, read with its mods. The Cheats list's first row is
    // that switch, then a row per cheat.
    std::vector<GameCheat> cheats_;
    bool cheats_enabled_ = true;
    ListView cheat_rows_;
    int game_options_ = 0;          // the category a game's own settings dialog shows
    ListView option_rows_;          // its rows
    std::atomic<bool> seed_edit_stop_{false};
    std::future<std::optional<std::int64_t>> seed_edit_;  // the keyboard, while it is open
    bool mapping_for_game_ = false; // the mapping dialog edits the game's own mapping
    ListView mapping_rows_;
    ListView menu_mapping_rows_; // the menu keybinds dialog's rows
    ListView room_rows_;         // Multiplayer > Public rooms: the rooms (room_row_ - 1 is the one chosen)
    std::vector<Profile> profiles_; // the people who play on this console
    std::string playing_;           // the one games start as
    ListView profile_rows_;
    int profile_remove_ = -1;       // the row Square was pressed on once (asked twice)

    // game files
    std::string browse_dir_;
    std::vector<std::string> browse_entries_; // ".." first unless at "/", then subfolders
    ListView files_;
    FolderInfo folder_info_;

    // language
    ListView language_;

    // Quick settings (quick.cpp): the game (an index into games_), its rows, and where it was
    // opened from.
    int quick_game_ = -1;
    ListView quick_rows_;
    bool quick_from_page_ = false;  // the game's settings page: Circle goes back there
    bool quick_after_failure_ = false;

    // the download sources
    Sources sources_;
    std::vector<Download> downloads_;
    std::uint64_t sources_generation_ = 0; // the sources' games as the Library's list has them
    bool lists_asked_ = false;             // the player asked for the game lists: the menu says when they are in
    float sources_wait_ = 0.0f;
    Game download_game_;                   // the game the download dialog shows (and then starts)
    std::string download_file_;            // its file once there (as its source names it)
    bool download_open_ = false;
    Game choice_game_;                     // the game the source dialog asks about
    bool choice_play_ = false;             // it is then played (else queued)
    ListView choice_rows_;
    tween::Spring download_fraction_;
    float download_time_ = 0.0f;
    ListView source_rows_; // Settings > Downloads: the sources, then the downloads

    // Settings > Apps
    std::vector<AppState> apps_;    // as last looked at
    bool apps_looked_ = false;      // where they are was asked for (Settings showed)
    bool apps_asked_ = false;       // GitHub was asked (the dialog opened)
    float apps_wait_ = 0.0f;
    ListView app_rows_;
    AppJob app_job_;                // the install, as last looked at
    bool app_working_ = false;      // an install runs
    // The launch payload, while it is asked to open an app (open_app takes a moment), and once it
    // took it the seconds since, until Nightshade closes.
    std::future<std::pair<AppOpen, std::string>> app_open_;
    int app_opening_ = -1;
    float app_closing_ = -1.0f;

    // Settings > Diagnostics > Back up to USB (backup.cpp).
    BackupStatus backup_;           // as last looked at
    bool backup_working_ = false;   // a backup runs, or its end is still to be taken
    bool backup_cancelling_ = false;
    float backup_wait_ = 0.0f;
    ListView backup_rows_;          // the drives

    // save sync
    SaveSync save_sync_;            // as last looked at
    float save_sync_wait_ = 0.0f;
    std::string sync_file_;         // the game that starts once its save data is in step
    std::string sync_title_;
    std::string sync_cover_;
    std::uint64_t sync_safe_ = 0;   // ... in safe mode (its title ID), else 0
    bool sync_launch_ = false;      // the dialog is for a game about to start
    bool sync_started_ = false;     // its sync was asked for (after the one before it ended)
    ListView sync_rows_;            // the answers to a conflict or a failure
    float sync_time_ = 0.0f;
    SaveSync sync_notice_;          // what the notice at the top right says
    float sync_notice_left_ = 0.0f; // seconds it still shows
    tween::Spring sync_notice_in_;

    // Settings > Save sync and pairing
    SaveSyncSetup sync_setup_;
    std::vector<PairServer> pair_servers_;
    float sync_setup_wait_ = 1000.0f; // read at once the first time Settings shows
    ListView sync_setup_rows_;
    bool sync_setup_choosing_ = false; // the rows are the servers to pair sync_setup_profile_ with
    int sync_setup_profile_ = 0;
    int pair_server_ = 0;
    int unlink_armed_ = -1;            // Square once on this profile: once more unlinks it
    PairingStatus pairing_;
    float pairing_wait_ = 0.0f;
    float pairing_time_ = 0.0f;
    QrCode pairing_qr_;
    std::string pairing_qr_text_;      // the address pairing_qr_ is of

    // Nightshade's own layout (showcase.cpp).
    std::vector<int> shelf_games_;     // the home screen's row of covers (indexes into games_)
    std::string continue_file_;
    void press_continue(Key key);
    void draw_continue(Canvas& c);
    std::string shelf_file_;           // ... the game its focus is on
    std::string library_file_;         // the game the Library's grid has the focus on
    ListView shelf_;                   // ... and where its focus is
    bool shelf_moved_ = false;         // the player has moved on the home screen: its focus stays theirs
    std::string art_wanted_;           // the art the selection asks for, shown once it rests there
    float art_wait_ = 0.0f;
    std::vector<int> library_view_;    // the Library's games as filtered and searched (indexes into games_)
    int library_pos_ = 0;              // the selection's place in it
    int library_filter_ = 0;           // 0 every game, 1 recently played, 2 favorites
    int library_system_ = 0;           // 0 all systems, otherwise kSystems index + 1
    int system_choice_ = 0;
    SystemSetup system_setup_;
    ListView system_setup_rows_;
    enum class FolderMode { saved, browse, results };
    FolderMode folder_mode_ = FolderMode::saved;
    Nightshade::Systems::System folder_system_ = Nightshade::Systems::System::switch1;
    ListView folder_rows_;
    std::string folder_directory_, folder_notice_;
    PhoneTransferSession phone_transfer_;
    bool phone_save_confirm_ = false;
    QrCode phone_transfer_qr_;
    Nightshade::Systems::System phone_transfer_system_ = Nightshade::Systems::System::switch1;
    std::vector<std::string> folder_entries_;
    std::vector<Nightshade::Systems::Root> managed_folders_;
    Nightshade::Systems::DiscoveryResult folder_results_;
    std::atomic<bool> folder_stop_{false};
    std::future<Nightshade::Systems::DiscoveryResult> folder_scan_;
    bool folder_remove_armed_ = false;
    int system_game_ = -1;
    int system_game_action_ = 0;
    static constexpr int kLibrarySystems = 4, kLibraryCollections = 5;
    std::optional<std::vector<Nightshade::Collections::Group>> collections_;
    std::string library_collection_, collection_game_;
    Modal collection_from_ = Modal::none;
    ListView collection_rows_;
    std::atomic<bool> collection_edit_stop_{false};
    std::future<std::optional<std::string>> collection_edit_;
    int library_header_ = -1;          // the focus on the search (0) or a filter (1-3); -1 on the grid
    std::string library_search_;       // what the search keeps (empty: every game)
    std::vector<std::string> favorites_; // the games' files marked as favorites (Services::favorites)
    std::atomic<bool> search_edit_stop_{false};
    std::future<std::optional<std::string>> search_edit_; // the keyboard, while it is open
    // The pages drawn a little smaller under the top bar (Multiplayer, About, Game files, Language):
    // their hints wait (draw_footer) and are drawn at full size after them.
    bool defer_footer_ = false;
    bool footer_pending_ = false;
    std::vector<Hint> footer_hints_;
    std::string footer_status_;
};

} // namespace pe::ui
