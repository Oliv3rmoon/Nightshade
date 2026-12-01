// ProsperoEden - The launcher: home, library, multiplayer, settings and their dialogs.
// Copyright (C) 2026 BlackBearReloaded
// SPDX-License-Identifier: GPL-3.0-or-later

#include "pe/ui/launcher.hpp"
#include "pe/ui/launch_commit.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>

namespace pe::ui
{

using audio::Cue;

namespace
{
// How long the notification of a newer release stays.
constexpr float kUpdateNoticeSeconds = 10.0f;
// The update dialog's full height (update.cpp).
constexpr float kUpdatePanelHeight = 688.0f;
} // namespace

namespace
{

constexpr Rect kScreen{0.0f, 0.0f, 1920.0f, 1080.0f};

// The game's case as a game starts: its cover the front of a case that turns about its upright
// axis, seen in perspective. A turn about that axis keeps every upright line upright, so each face
// is drawn as upright slices of the picture, each as tall as perspective makes its place: no new
// shape for the renderer, and the slices meet exactly. The back is the cover darkened; the spine
// is the cover's edge stretched and tinted, as a printed case wraps its art. turn: radians from
// facing front. False when the cover is not there yet, or the game has none: the flat cover then.
bool game_case(Canvas &c, const std::string &path, const Rect &face, float turn, Color tint)
{
    const Cover image = c.textures.cover(path, face.w);
    if (image.texture == 0 || image.missing)
        return false;
    const float w = face.w;
    const float h = face.h;
    const float depth = w * 0.13f;
    const float cx = face.x + w * 0.5f;
    const float cy = face.y + h * 0.5f;
    const float focal = w * 3.2f;
    const float cs = std::cos(turn);
    const float sn = std::sin(turn);
    struct Seen
    {
        float x;
        float scale;
        float z;
    };
    // Where a point of the case (x across it, z towards the viewer) shows, and how much nearer it is.
    const auto see = [&](float x, float z)
    {
        const float rx = x * cs + z * sn;
        const float rz = -x * sn + z * cs;
        const float scale = focal / std::max(focal - rz, 1.0f);
        return Seen{cx + rx * scale, scale, rz};
    };
    const float fade = tween::cubic_out(image.age / 0.22f);
    // One face from (x0, z0) to (x1, z1), walked so that it reads left to right where it shows, as
    // `strips` slices of the picture's u0..u1 in `base`, lit by how squarely it faces the viewer.
    const auto side = [&](float x0, float z0, float x1, float z1, int strips, float u0, float u1, Color base,
                          float light)
    {
        const Color ink{base.r * light, base.g * light, base.b * light, fade};
        for (int i = 0; i < strips; ++i)
        {
            const float a = static_cast<float>(i) / static_cast<float>(strips);
            const float b = static_cast<float>(i + 1) / static_cast<float>(strips);
            const Seen l = see(x0 + (x1 - x0) * a, z0 + (z1 - z0) * a);
            const Seen r = see(x0 + (x1 - x0) * b, z0 + (z1 - z0) * b);
            if (r.x <= l.x)
                continue;
            const float tall = h * 0.5f * (l.scale + r.scale);
            c.list.image(image.texture, {l.x, cy - tall * 0.5f, r.x - l.x, tall},
                         {u0 + (u1 - u0) * a, 0.0f, (u1 - u0) * (b - a), 1.0f}, ink);
        }
    };
    const float half = w * 0.5f;
    const float thick = depth * 0.5f;
    // The faces that show: the front or the back, and the spine on one side; the farther first.
    const bool front = cs >= 0.0f;
    const bool right = sn < 0.0f;
    const float face_z = see(0.0f, front ? thick : -thick).z;
    const float spine_z = see(right ? half : -half, 0.0f).z;
    const auto draw_face = [&]
    {
        const Color white{1.0f, 1.0f, 1.0f, 1.0f};
        if (front)
            side(-half, thick, half, thick, 48, 0.0f, 1.0f, white, 0.62f + 0.38f * std::fabs(cs));
        else
            side(half, -thick, -half, -thick, 48, 0.0f, 1.0f, tint, 0.36f * (0.62f + 0.38f * std::fabs(cs)));
    };
    const auto draw_spine = [&]
    {
        const float light = 0.30f + 0.36f * std::fabs(sn);
        if (right)
            side(half, thick, half, -thick, 8, 0.97f, 1.0f, tint, light);
        else
            side(-half, -thick, -half, thick, 8, 0.0f, 0.03f, tint, light);
    };
    if (spine_z < face_z)
    {
        draw_spine();
        draw_face();
    }
    else
    {
        draw_face();
        draw_spine();
    }
    return true;
}

} // namespace

Launcher::Launcher(Services &services, Textures &textures, const Fonts &fonts, bool first_start,
                   std::future<std::vector<Game>> previous_scan)
    : services_(services), textures_(textures), fonts_(fonts), first_start_(first_start),
      scan_(std::move(previous_scan))
{
    version_ = services_.version();
    clock_ = services_.clock();
    prefs_ = services_.preferences();
    // The look the player chose; a theme this build does not have leaves the first in use.
    use_theme(prefs_.theme);
    use_accent(prefs_.accent);
    sources_ = services_.sources();
    sources_generation_ = sources_.generation; // the list read below has the sources' games
    downloads_ = services_.downloads();
    favorites_ = services_.favorites();
    apply_look();
    read_profiles();
    read_home();
    home_session_ = session_line(home_.last_title_id);
    home_focus_ = 0;
    home_springs_[0].snap(1.0f);
    rail_active_[0].snap(1.0f);
    settings_.wrap = false;
    settings_.visible = th().showcase ? 9 : th().list_settings ? 10 : 14;
    settings_.pitch = th().showcase ? 88.0f : th().list_settings ? 84.0f : 88.0f;
    settings_.reset(settings_rows(), 0);
    section_.snap(1.0f);
    detail_.snap(1.0f);
    cue(home_.launch_failed ? Cue::notify : first_start ? Cue::welcome : Cue::resume);
    opening_on_ = first_start && textures_.splash() != 0;
    if (scan_.valid()) library_refresh_pending_ = true;
    else start_scan();
}

Launcher::~Launcher()
{
    if (!folder_phone_.url.empty()) services_.stop_phone_transfer();
    folder_stop_ = true;
    if (folder_scan_.valid()) folder_scan_.wait();
    cover_stop_ = true;
    if (cover_browse_task_.valid()) cover_browse_task_.wait();
    if (cover_change_task_.valid()) cover_change_task_.wait();
    room_directory_stop_ = true;
    if (room_directory_request_.valid()) room_directory_request_.wait();
    room_edit_stop_ = true;
    if (room_edit_.valid()) room_edit_.wait();
    seed_edit_stop_ = true;
    if (seed_edit_.valid()) seed_edit_.wait();
    search_edit_stop_ = true;
    if (search_edit_.valid()) search_edit_.wait();
    collection_edit_stop_ = true;
    if (collection_edit_.valid()) collection_edit_.wait();
    if (app_open_.valid()) app_open_.wait();
    // The game list may still be reading; it uses the services this launcher was given.
    if (scan_.valid())
        scan_.wait();
}

std::vector<Cue> Launcher::take_cues()
{
    std::vector<Cue> result;
    result.swap(cues_);
    return result;
}

void Launcher::say(const std::string &text, bool warning)
{
    // A warning goes over whatever the menu shows as a card any button closes
    // (draw_message_popup); "Saved..." and status lines stay where the screen has room for them.
    if (warning)
    {
        popup_ = text;
        message_.clear();
    }
    else
        message_ = text;
    message_warning_ = warning;
    message_age_ = 0.0f;
}

void Launcher::open(Screen screen, bool forward)
{
    leaving_ = screen_;
    screen_ = screen;
    forward_ = forward;
    rail_focus_ = false;
    screen_time_ = 0.0f;
    transition_.start(th().screen_seconds);
    message_.clear();
    popup_.clear();
    cue(forward ? Cue::open : Cue::back);
}

void Launcher::open_modal(Modal modal)
{
    modal_ = modal_shown_ = modal;
    option_ = 0;
    option_cursor_.snap(dialog_row_top(modal, 0));
    message_.clear();
    popup_.clear();
    // Switches show their state at once; they only animate when changed.
    const std::array<bool, 8> states = switch_states(modal);
    for (std::size_t i = 0; i < states.size(); ++i)
        switches_[i].snap(states[i] ? 1.0f : 0.0f);
    cue(Cue::modal_open);
}

std::array<bool, 8> Launcher::switch_states(Modal modal) const
{
    switch (modal)
    {
    case Modal::video:
        return {prefs_.hud, false, false};
    case Modal::performance:
        return {prefs_.block_list,  prefs_.async_shaders,     prefs_.fast_gpu, prefs_.unsafe_cpu,
                prefs_.unsafe_dma,  prefs_.reactive_flushing, prefs_.skip_invalidation,
                prefs_.compact_memory};
    case Modal::audio:
        return {prefs_.mute, false, false};
    case Modal::controls:
        return {prefs_.vibration, false, false};
    case Modal::accessibility:
        return {prefs_.large_text, prefs_.high_contrast, prefs_.reduce_motion};
    case Modal::wallpaper:
        return {}; // no switches: the dialog only lists the folder's images
    default:
        return {prefs_.detailed_logging, prefs_.immediate_logs, prefs_.update_notices, prefs_.test_builds};
    }
}

void Launcher::close_modal()
{
    if (!folder_phone_.url.empty()) {
        services_.stop_phone_transfer();
        folder_phone_ = {};
        folder_phone_qr_ = {};
        library_refresh_pending_ = true;
    }
    modal_ = Modal::none;
    message_.clear();
    popup_.clear();
    cue(Cue::modal_close);
}

void Launcher::apply_look()
{
    look() = {prefs_.large_text, prefs_.high_contrast, prefs_.reduce_motion};
}

bool Launcher::save_preferences(bool quiet)
{
    const bool saved = services_.set_preferences(prefs_);
    if (!saved)
        say(tr("Could not save settings. Please try again."), true);
    else if (quiet)
        message_.clear();
    else
        say(tr("Saved. Applies when a game starts."));
    return saved;
}

void Launcher::launch(const std::string &file, const std::string &title, const std::string &cover,
                      std::uint64_t safe_title)
{
    // A game whose file was taken away since the menu showed it is not started: it leaves the
    // menu instead.
    if (!services_.game_exists(file))
    {
        read_home();
        drop_missing_games();
        say(tr("ROM missing from the game files folder"), true);
        cue(Cue::error);
        return;
    }
    // Its save data first, when the profile keeps it on a server.
    if (const auto problem = services_.game_launch_problem(file); !problem.empty())
    {
        say(problem, true);
        cue(Cue::error);
        return;
    }
    if (services_.save_sync_wanted(file))
    {
        sync_file_ = file;
        sync_title_ = title;
        sync_cover_ = cover;
        sync_safe_ = safe_title;
        sync_launch_ = true;
        sync_started_ = false;
        sync_time_ = 0.0f;
        save_sync_wait_ = 1.0f; // looked at in this frame's update
        modal_ = modal_shown_ = Modal::save_sync;
        message_.clear();
        cue(Cue::modal_open);
        return;
    }
    start_game(file, title, cover, safe_title);
}

void Launcher::start_game(const std::string &file, const std::string &title, const std::string &cover,
                          std::uint64_t safe_title, bool resume_frame)
{
    if (const auto problem = services_.game_launch_problem(file); !problem.empty()) {
        say(problem, true);
        cue(Cue::error);
        return;
    }
    if (!services_.can_launch_game()) {
        say(tr("Join a room successfully or leave it before starting a game."), true);
        cue(Cue::error);
        return;
    }
    // Safe Launch: armed for this start of this game, or taken back (0) for any other start.
    services_.arm_safe_launch(safe_title);
    selected_game_ = commit_launch(services_, file);
    if (selected_game_.empty())
    {
        services_.arm_safe_launch(0);
        say(tr("Game cannot start now."), true);
        cue(Cue::error);
        return;
    }
    frame_resume_requested_ = resume_frame;
    launch_safe_ = safe_title != 0;
    launch_title_ = title;
    launch_cover_ = cover;
    launch_.start(th().launch_seconds);
    press_ = 1.0f;
    cue(Cue::launch);
}

void Launcher::press(Key key)
{
    if (!selected_game_.empty())
        return; // a game is starting
    if (opening_on_ && opening_ < opening_reveal())
    {
        // Any button ends the opening's first part: the menu comes at once.
        opening_ = opening_reveal();
        return;
    }
    key = menu_key_for(key, prefs_.menu_bind); // the core menu buttons the user has chosen
    // Any button closes a warning's card, and the press still does its own work: "press again"
    // stays one press, and a change that fails again says so in the same frame.
    popup_.clear();
    if (modal_ == Modal::game)
        return press_game(key);
    if (modal_ == Modal::mods)
        return press_mods(key);
    if (modal_ == Modal::cheats)
        return press_cheats(key);
    if (modal_ == Modal::game_options)
        return press_game_options(key);
    if (modal_ == Modal::mapping)
        return press_mapping(key);
    if (modal_ == Modal::menu_mapping)
        return press_menu_mapping(key);
    if (modal_ == Modal::hud)
        return press_hud(key);
    if (modal_ == Modal::profiles)
        return press_profiles(key);
    if (modal_ == Modal::update)
        return press_update(key);
    if (modal_ == Modal::download)
        return press_download(key);
    if (modal_ == Modal::source)
        return press_choice(key);
    if (modal_ == Modal::sources)
        return press_sources(key);
    if (modal_ == Modal::apps)
        return press_apps(key);
    if (modal_ == Modal::backup)
        return press_backup(key);
    if (modal_ == Modal::quick)
        return press_quick(key);
    if (modal_ == Modal::save_sync)
        return press_save_sync(key);
    if (modal_ == Modal::sync_setup)
        return press_sync_setup(key);
    if (modal_ == Modal::pairing)
        return press_pairing(key);
    if (modal_ == Modal::community)
        return press_community(key);
    if (modal_ == Modal::collections)
        return press_collections(key);
    if (modal_ == Modal::systems)
        return press_systems(key);
    if (modal_ == Modal::system_setup)
        return press_system_setup(key);
    if (modal_ == Modal::game_folders)
        return press_game_folders(key);
    if (modal_ == Modal::system_game)
        return press_system_game(key);
    if (modal_ == Modal::cover_art)
        return press_cover_art(key);
    if (modal_ != Modal::none)
        return press_dialog(key);
    // The rail, and the sections it holds: L1 and R1 go from one to the next.
    if (rail_focus_)
        return press_rail(key);
    if ((key == Key::l1 || key == Key::r1) && at_section())
    {
        const int current = section();
        const int index = th().showcase && current == kContinueSection ? kSections - 1 : current;
        int next = (index + (key == Key::r1 ? 1 : kSections - 1)) % kSections;
        if (th().showcase && next == kSections - 1) next = kContinueSection;
        if (th().top_nav && !th().showcase && next == 1)
            next = key == Key::r1 ? 2 : 0;
        go_section(next);
        return;
    }
    if (screen_ == Screen::home && key == Key::options && !games_loaded_ && scan_.valid())
    {
        finish_scan();
        if (scan_.valid())
        {
            say(tr("Reading..."));
            return;
        }
    }
    switch (screen_)
    {
    case Screen::home:
        return press_home(key);
    case Screen::library:
        return th().showcase ? press_showcase_library(key) : press_library(key);
    case Screen::continue_wall:
        return press_continue(key);
    case Screen::multiplayer:
        return press_multiplayer(key);
    case Screen::settings:
        return press_settings(key);
    case Screen::files:
        return press_files(key);
    case Screen::language:
        return press_language(key);
    case Screen::about:
        if (key == Key::circle)
            go_section(th().showcase ? 3 : 0); // Nightshade's About is a page of Settings
        else if (key == Key::left)
            focus_rail();
        return;
    }
}

void Launcher::update(float dt)
{
    time_ += dt;
    intro_ += dt;
    if (opening_on_)
    {
        opening_ += dt;
        // The menu's parts arrive as the launch picture leaves, a moment after the mark set off.
        if (opening_ < opening_reveal() + (look().reduce_motion ? 0.0f : 0.14f))
            intro_ = 0.0f;
        if (opening_ >= opening_reveal() + opening_handover())
        {
            opening_on_ = false;
            textures_.drop_splash();
        }
    }
    screen_time_ += dt;
    message_age_ += dt;
    backdrop_.update(dt);
    // The wallpaper (Settings > Appearance > Wallpaper): the same call with the same file does
    // nothing, so the choice is only read when it changed. Which folder has it (the game files
    // folder's or the data folder's) is looked up when the choice changes.
    if (!wallpaper_looked_ || wallpaper_name_ != prefs_.wallpaper)
    {
        wallpaper_name_ = prefs_.wallpaper;
        wallpaper_path_ = prefs_.wallpaper.empty() ? std::string{} : services_.wallpaper_file(prefs_.wallpaper);
        wallpaper_looked_ = true;
    }
    textures_.load_wallpaper(wallpaper_path_);
    if (th().game_backdrop)
    {
        if (screen_ == Screen::home && !home_.last_cover.empty())
            textures_.load_game_backdrop(home_.last_cover);
        else if (screen_ == Screen::library && !games_.empty())
            textures_.load_game_backdrop(games_[static_cast<std::size_t>(library_.selected)].cover);
        else
            textures_.clear_game_backdrop();
    }
    // Nightshade's home screen shows the selected game's art: made once the selection rests on a
    // game (at once when there is none yet), never every frame.
    if (th().showcase)
    {
        std::string wanted = textures_.game_art_path();
        if (screen_ == Screen::home)
        {
            if (library_.selected >= 0 && library_.selected < static_cast<int>(games_.size()))
                wanted = games_[static_cast<std::size_t>(library_.selected)].cover;
            else if (screen_ == Screen::home)
                wanted = home_.last_cover;
        }
        if (wanted != art_wanted_)
        {
            art_wanted_ = wanted;
            art_wait_ = 0.0f;
        }
        art_wait_ += dt;
        if (wanted != textures_.game_art_path() && (art_wait_ >= 0.15f || textures_.game_art() == 0))
            textures_.show_game_art(wanted);
    }
    textures_.pump(dt);
    finish_scan();
    poll_game_folders();
    poll_cover_art();
    poll_search();
    poll_collection_name();
    poll_sources(dt);
    poll_library_refresh(dt);
    poll_apps(dt);
    poll_backup(dt);
    poll_save_sync(dt);
    poll_pairing(dt);
    refresh_sync_setup(dt);
    update_multiplayer();
    update_game_options();
    update_controllers(dt);
    transition_.update(dt);
    press_ = std::max(0.0f, press_ - dt / 0.18f);

    modal_open_.target = modal_ != Modal::none ? 1.0f : 0.0f;
    modal_open_.update(dt, 20.0f);
    if (modal_ == Modal::none && modal_open_.value < 0.01f)
        modal_shown_ = Modal::none;
    const bool home_dim = screen_ == Screen::home ||
                         (th().top_nav && (screen_ == Screen::library || screen_ == Screen::settings));
    dim_.target = home_dim ? 0.0f : 1.0f;
    dim_.update(dt, 8.0f);

    const Theme &t = th();
    for (std::size_t i = 0; i < home_springs_.size(); ++i)
    {
        home_springs_[i].target = static_cast<int>(i) == home_focus_ && !rail_focus_ && !home_on_grid_ && !home_on_recents_ ? 1.0f : 0.0f;
        home_springs_[i].update(dt, t.focus_spring);
    }
    for (std::size_t i = 0; i < settings_springs_.size(); ++i)
    {
        settings_springs_[i].target = static_cast<int>(i) == settings_.selected && !rail_focus_ ? 1.0f : 0.0f;
        settings_springs_[i].update(dt, t.focus_spring);
    }
    rail_open_.target = rail_focus_ ? 1.0f : 0.0f;
    rail_open_.update(dt, 18.0f);
    for (int i = 0; i < kSections; ++i)
    {
        const std::size_t index = static_cast<std::size_t>(i);
        rail_springs_[index].target = rail_focus_ && rail_index_ == i ? 1.0f : 0.0f;
        rail_springs_[index].update(dt, t.focus_spring);
        rail_active_[index].target = section() == i ? 1.0f : 0.0f;
        rail_active_[index].update(dt, 14.0f);
    }
    rail_active_[kContinueSection].target = screen_ == Screen::continue_wall ? 1.0f : 0.0f;
    rail_active_[kContinueSection].update(dt, 14.0f);
    library_.update(dt);
    grid_rows_.update(dt);
    shelf_.update(dt);
    if (th().showcase)
        keep_showcase_selection();
    grid_x_.update(dt, t.cursor_spring);
    grid_y_.update(dt, t.cursor_spring);
    pane_.target = modal_ == Modal::game_options || modal_ == Modal::mods || modal_ == Modal::cheats ||
                           (modal_ == Modal::mapping && mapping_for_game_) ? 1.0f : 0.0f;
    pane_.update(dt, 18.0f);
    settings_.update(dt);
    files_.update(dt);
    folder_rows_.update(dt);
    system_setup_rows_.update(dt);
    language_.update(dt);
    video_rows_.update(dt);
    performance_rows_.update(dt);
    controls_rows_.update(dt);
    accent_rows_.update(dt);
    wallpaper_rows_.update(dt);
    diagnostics_rows_.update(dt);
    game_rows_.update(dt);
    mod_rows_.update(dt);
    cheat_rows_.update(dt);
    option_rows_.update(dt);
    mapping_rows_.update(dt);
    menu_mapping_rows_.update(dt);
    room_rows_.update(dt);
    hud_rows_.update(dt);
    profile_rows_.update(dt);
    source_rows_.update(dt);
    app_rows_.update(dt);
    backup_rows_.update(dt);
    choice_rows_.update(dt);
    sync_rows_.update(dt);
    sync_setup_rows_.update(dt);
    quick_rows_.update(dt);
    home_recent_y_.update(dt, t.cursor_spring);
    mode_.target = selected_docked_ ? 0.0f : 1.0f;
    mode_.update(dt, 22.0f);
    const bool mods_on = library_.selected >= 0 && library_.selected < static_cast<int>(games_.size()) &&
                         games_[static_cast<std::size_t>(library_.selected)].mods_enabled;
    mods_switch_.target = mods_on ? 1.0f : 0.0f;
    mods_switch_.update(dt, 22.0f);
    detail_.target = 1.0f;
    detail_.update(dt, 14.0f);
    if (!selected_read_ && (screen_ == Screen::library || (screen_ == Screen::home && th().minimal_home)) &&
        detail_.value > 0.5f)
        read_selected_details();
    section_.target = 1.0f;
    section_.update(dt, 14.0f);
    if (modal_ != Modal::none)
        option_cursor_.target = dialog_row_top(modal_, option_);
    option_cursor_.update(dt, t.cursor_spring);
    const std::array<bool, 8> states = switch_states(modal_shown_);
    for (std::size_t i = 0; i < states.size(); ++i)
    {
        switches_[i].target = states[i] ? 1.0f : 0.0f;
        switches_[i].update(dt, 22.0f);
    }

    // Games removed from the game files folder while the menu is open leave it within a moment.
    presence_wait_ += dt;
    if (presence_wait_ >= 2.0f && selected_game_.empty())
    {
        presence_wait_ = 0.0f;
        check_games_present();
    }

    // A newer release: the update dialog, or a notification when the app cannot install it.
    update_offer(dt);
    update_install(dt);
    // The community's card, once, when nothing else wants the screen.
    offer_community();
    if (update_notice_left_ > 0.0f)
        update_notice_left_ = std::max(0.0f, update_notice_left_ - dt);
    // It slides away over its last moments.
    update_notice_in_.target = update_notice_left_ > 0.4f ? 1.0f : 0.0f;
    update_notice_in_.update(dt, 14.0f);

    clock_wait_ += dt;
    if (clock_wait_ >= 1.0f)
    {
        clock_wait_ = 0.0f;
        clock_ = services_.clock();
    }

    if (!selected_game_.empty())
    {
        launch_.update(dt);
        if (!launch_.running)
            done_ = true;
    }
}

void Launcher::update_offer(float dt)
{
    (void)dt;
    if (!update_waiting_ && update_notice_left_ <= 0.0f && selected_game_.empty() && update_.version.empty())
    {
        UpdateOffer offer;
        if (services_.take_update(&offer) && !offer.version.empty())
        {
            // "v1.000.050" and "1.000.050" both read as the number.
            const std::string &newer = offer.version;
            update_version_ = newer.size() > 1 && (newer[0] == 'v' || newer[0] == 'V') ? newer.substr(1) : newer;
            update_test_build_ = offer.test_build;
            // Update notices off (Settings > Diagnostics): neither the dialog nor the notification.
            // The version stays known, and About names it.
            if (!prefs_.update_notices)
                return;
            if (offer.installable && first_start_)
            {
                // Asked each time the app opens (not on returning from a game).
                update_ = offer;
                notes_laid_out_ = false;
                update_waiting_ = true;
            }
            else
            {
                update_notice_left_ = kUpdateNoticeSeconds;
                cue(Cue::notify);
            }
        }
    }
    // The dialog waits for the welcome and for whatever dialog is open to close.
    if (update_waiting_ && modal_ == Modal::none && modal_shown_ == Modal::none && !transition_.running &&
        selected_game_.empty() && intro_ > 1.2f)
    {
        update_waiting_ = false;
        update_stage_ = UpdateStage::offer;
        update_stage_time_ = 0.0f;
        update_choice_ = 0;
        update_choice_x_.snap(0.0f);
        update_height_.snap(kUpdatePanelHeight);
        rail_focus_ = false;
        modal_ = modal_shown_ = Modal::update;
        message_.clear();
        cue(Cue::notify);
    }
}

void Launcher::draw_screen(Canvas &c, Screen screen)
{
    drawing_shown_ = screen == screen_;
    if (th().showcase)
    {
        switch (screen)
        {
        case Screen::home:
            return draw_home(c);
        case Screen::library:
            return draw_showcase_library(c);
        case Screen::continue_wall:
            return draw_continue(c);
        case Screen::settings:
            return draw_settings(c);
        default:
            break;
        }
        // The other pages keep their own layout, a little smaller under the top bar; About is a page
        // of Settings (its column at the left), Multiplayer says where it stands at the left.
        if (screen == Screen::about)
            draw_settings(c);
        if (screen == Screen::multiplayer)
            draw_showcase_intro(c);
        c.list.push_transform(0.92f, 960.0f, 960.0f, 0.0f, 0.0f);
        defer_footer_ = true;
        footer_pending_ = false;
        if (screen == Screen::multiplayer)
            draw_multiplayer(c);
        else if (screen == Screen::files)
            draw_files(c);
        else if (screen == Screen::language)
            draw_language(c);
        else
            draw_about(c);
        defer_footer_ = false;
        c.list.pop_transform();
        if (footer_pending_)
            draw_showcase_footer(c, footer_hints_.data(), static_cast<int>(footer_hints_.size()), footer_status_);
        return;
    }
    if (th().top_nav)
    {
        draw_home(c);
        if (screen == Screen::home)
        {
            draw_library(c);
            return;
        }
        {
            switch (screen)
            {
            case Screen::library:
                return draw_library(c);
            case Screen::multiplayer:
                return draw_multiplayer(c);
            case Screen::settings:
                return draw_settings(c);
            case Screen::files:
                return draw_files(c);
            case Screen::language:
                return draw_language(c);
            case Screen::about:
                return draw_about(c);
            default:
                break;
            }
        }
        return;
    }
    switch (screen)
    {
    case Screen::home:
        return draw_home(c);
    case Screen::library:
        return draw_library(c);
    case Screen::continue_wall:
        return draw_continue(c);
    case Screen::multiplayer:
        return draw_multiplayer(c);
    case Screen::settings:
        return draw_settings(c);
    case Screen::files:
        return draw_files(c);
    case Screen::language:
        return draw_language(c);
    case Screen::about:
        return draw_about(c);
    }
}

std::string Launcher::update_text(std::string_view text)
{
    // The update texts name homebrew.page, which every catalog keeps as it is
    // (tools/launcher/strings.py checks it): a build that asks GitHub says GitHub there.
    std::string out{text};
    const std::string source = services_.update_source();
    const std::size_t at = out.find("homebrew.page");
    if (at != std::string::npos && source != "homebrew.page")
        out.replace(at, std::string_view{"homebrew.page"}.size(), source);
    return out;
}

void Launcher::draw_update_notice(Canvas &c)
{
    const float shown = tween::clamp01(update_notice_in_.value);
    if (shown <= 0.01f || update_version_.empty())
        return;
    gfx::DrawList &list = c.list;
    const Theme &t = th();
    // Top right, over whatever the menu shows; it comes in from the right edge.
    const Rect card{1344.0f, 44.0f, 480.0f, 108.0f};
    list.push_opacity(shown);
    list.push_transform(1.0f, 0.0f, 0.0f, (1.0f - shown) * 72.0f * motion(), 0.0f);
    glass(c, card, t.radius_card, t.panel.with_alpha(0.97f), t.accent.with_alpha(0.55f), 1.4f);
    // A mark at the left: a disc of the accent with an arrow up.
    const float cx = card.x + 48.0f;
    const float cy = card.y + 50.0f;
    list.circle(cx, cy, 22.0f, t.accent);
    list.line(cx, cy + 9.0f, cx, cy - 9.0f, 2.8f, t.on_accent);
    list.line(cx - 8.0f, cy - 2.0f, cx, cy - 10.0f, 2.8f, t.on_accent);
    list.line(cx + 8.0f, cy - 2.0f, cx, cy - 10.0f, 2.8f, t.on_accent);
    {
        const Heavy heavy(c, 0.6f);
        // A test build (Settings > Diagnostics > Test builds) says so.
        text_shrink(c, update_test_build_ ? tr("Test build available") : tr("Update available"), card.x + 88.0f,
                    baseline(card.y + 18.0f, 34.0f, t.size_text), t.size_text, t.title, card.w - 112.0f);
    }
    text_shrink(c, update_text(fill(tr("Version {0} is on homebrew.page"), {update_version_})), card.x + 88.0f,
                baseline(card.y + 54.0f, 30.0f, t.size_small), t.size_small, t.copy, card.w - 112.0f);
    // The time it has left.
    const float left = tween::clamp01(update_notice_left_ / kUpdateNoticeSeconds);
    list.rounded_rect({card.x + 22.0f, card.y + card.h - 12.0f, (card.w - 44.0f) * left, 3.0f}, 1.5f,
                      t.accent.with_alpha(0.8f));
    list.pop_transform();
    list.pop_opacity();
}

void Launcher::draw_message_popup(Canvas &c)
{
    if (popup_.empty())
        return;
    gfx::DrawList &list = c.list;
    const Theme &t = th();
    // At the middle, over whatever the menu shows: it fades in and settles in place.
    const Rect card{480.0f, 400.0f, 960.0f, 240.0f};
    const float shown = tween::clamp01(message_age_ * 4.0f);
    list.push_opacity(shown);
    list.push_transform(1.0f - 0.03f * (1.0f - shown) * motion(), 960.0f, 520.0f, 0.0f,
                        (1.0f - shown) * 18.0f * motion());
    glass(c, card, t.radius_card, t.panel.with_alpha(0.97f), t.warning.with_alpha(0.7f), 1.6f);
    // The result with the warning's mark, as a dialog's own line draws it.
    notice_block(c, popup_, card.x + 44.0f, baseline(card.y + 44.0f, 36.0f, t.size_text),
                 t.size_text, 36.0f, t.warning, card.w - 88.0f, 3, true);
    // Any button closes it.
    static constexpr Hint kClose[] = {{Pad::cross, TR("Close")}};
    draw_menu_hints(c, kClose, 1, card.x + 44.0f, card.y + card.h - 44.0f, t.copy, card.w - 88.0f);
    list.pop_transform();
    list.pop_opacity();
}

void Launcher::draw_launch(Canvas &c)
{
    const Theme &t = th();
    const float p = launch_.progress();
    // The menu dims, the game's cover steps forward with its name, then everything goes dark.
    const float black = tween::cubic_in_out((p - 0.50f) / 0.50f);
    const float veil = std::max(0.88f * tween::cubic_out(p / 0.22f), black);
    c.list.rounded_rect(kScreen, 0.0f, t.scrim.with_alpha(veil));

    const float leave = 1.0f - tween::cubic_in_out((p - 0.62f) / 0.38f);
    // The cover flies from where it was pressed to the middle, a little past its size before it
    // rests; with reduced motion it is simply there.
    const Rect rest{790.0f, 250.0f, 340.0f, 340.0f};
    const float fly = look().reduce_motion ? 1.0f : tween::back_out(p / 0.50f);
    const Rect art{tween::lerp(launch_from_.x, rest.x, fly), tween::lerp(launch_from_.y, rest.y, fly),
                   tween::lerp(launch_from_.w, rest.w, fly), tween::lerp(launch_from_.h, rest.h, fly)};
    const float corner = t.radius_card + (t.radius_panel - t.radius_card) * tween::clamp01(fly);
    c.list.push_opacity(leave * (look().reduce_motion ? tween::clamp01(p / 0.18f) : 1.0f));
    c.list.shadow({art.x - 30.0f, art.y - 10.0f, art.w + 60.0f, art.h + 60.0f}, 60.0f, 120.0f,
                  t.highlight.with_alpha(0.16f * tween::clamp01(fly)));
    // The game's case turns as it comes forward: a turn and a quarter, slowing to face the player as
    // it lands, then it rests. Reduced motion, or no cover to make a case of: the cover as it is.
    const float turn = -1.25f * 6.2831853f * (1.0f - tween::cubic_out(p / 0.60f));
    if (look().reduce_motion || !game_case(c, launch_cover_, art, turn, gfx::mix(t.accent_pale, Color{1.0f, 1.0f, 1.0f, 1.0f}, 0.7f)))
        cover(c, launch_cover_, art, corner, 1.6f);
    c.list.pop_opacity();
    // Its name comes in under it once it is nearly there.
    const float named = tween::cubic_out((p - 0.22f) / 0.30f);
    c.list.push_opacity(named * leave);
    c.list.push_transform(1.0f, 0.0f, 0.0f, 0.0f, (1.0f - named) * 18.0f * motion());
    kicker(c, launch_safe_ ? tr("STARTING IN SAFE MODE") : tr("STARTING"), 960.0f, 664.0f, t.accent, 1200.0f,
           Align::center);
    {
        const Heavy heavy(c);
        text_fit(c, launch_title_, 960.0f, 730.0f, t.size_display, t.title, 1400.0f, Align::center);
    }
    c.list.pop_transform();
    c.list.pop_opacity();
}

// The opening's two parts, in seconds: the launch picture with the mark over it, then the picture
// leaving while the mark goes to its place on the rail. With reduced motion the picture is held a
// moment and fades.
float Launcher::opening_reveal() const
{
    return look().reduce_motion ? 0.30f : 1.05f;
}

float Launcher::opening_handover() const
{
    return look().reduce_motion ? 0.45f : 0.70f;
}

void Launcher::draw_opening(Canvas &c)
{
    gfx::DrawList &list = c.list;
    const Theme &t = th();
    const Color white{1.0f, 1.0f, 1.0f, 1.0f};
    const float reveal = opening_reveal();
    const float handover = opening_handover();
    const float leave = tween::cubic_in_out((opening_ - reveal) / handover);
    // The console's own launch picture, as the console showed it. It is the menu's artwork before
    // the menu dims it, so it moves to where that artwork lies and the two are one as it leaves.
    const float nearer = tween::cubic_in_out(opening_ / (reveal + handover)) * motion();
    const Rect art = backdrop_.art();
    const Rect picture{tween::lerp(kScreen.x, art.x, nearer), tween::lerp(kScreen.y, art.y, nearer),
                       tween::lerp(kScreen.w, art.w, nearer), tween::lerp(kScreen.h, art.h, nearer)};
    list.push_opacity(1.0f - leave);
    list.image(textures_.splash(), picture, {0.0f, 0.0f, 1.0f, 1.0f}, white);
    list.pop_opacity();
    if (look().reduce_motion || textures_.brand() == 0)
        return;

    // The mark comes forward over the picture's light, then goes to its place on the rail.
    const float shown = tween::cubic_out((opening_ - 0.12f) / 0.40f);
    const float settle = tween::back_out(tween::clamp01((opening_ - 0.12f) / 0.55f));
    const float fly = tween::cubic_in_out((opening_ - reveal) / (handover * 0.68f));
    const float stay = 1.0f - fly;
    // Its place: the rail's top, or Nightshade's top bar.
    const bool bar = t.showcase;
    const float side = tween::lerp(232.0f * (0.84f + 0.16f * settle), bar ? kShowcaseMark.w : 64.0f, fly);
    const float cx = tween::lerp(960.0f, bar ? kShowcaseMark.x + kShowcaseMark.w * 0.5f :
                                               (layout::kRail - 64.0f) * 0.5f + 32.0f, fly);
    const float cy = tween::lerp(500.0f, bar ? kShowcaseMark.y + kShowcaseMark.h * 0.5f : 72.0f, fly);
    const Rect mark{cx - side * 0.5f, cy - side * 0.5f, side, side};
    const float corner = tween::lerp(54.0f, 18.0f, fly);
    // A pool of dusk around it, so the mark and its name read on any picture.
    list.shadow({cx - 380.0f, cy - 270.0f, 760.0f, 680.0f}, 330.0f, 420.0f, t.base.with_alpha(0.46f * shown * stay));
    list.shadow({mark.x - 14.0f, mark.y - 14.0f, mark.w + 28.0f, mark.h + 28.0f}, corner + 14.0f, 80.0f,
                t.highlight.with_alpha(0.34f * shown * stay));
    // (Nightshade's mark is the flower alone: no square of its own to shade or edge.)
    if (!bar)
        list.shadow({mark.x + 4.0f, mark.y + side * 0.10f, mark.w - 8.0f, mark.h - 4.0f}, corner, side * 0.20f,
                    Color{0.0f, 0.0f, 0.0f, 0.55f * shown});
    list.rounded_image(textures_.brand(), mark, {0.0f, 0.0f, 1.0f, 1.0f}, corner, white.with_alpha(shown));
    if (!bar)
        list.bordered_rect(mark, corner, white.with_alpha(0.0f), 1.5f, white.with_alpha(0.16f * shown * stay));
    // Two rings of light leave it, one after the other.
    for (const float begun : {0.40f, 0.62f})
    {
        const float out = tween::clamp01((opening_ - begun) / 0.62f);
        if (out <= 0.0f || out >= 1.0f)
            continue;
        const float grown = 46.0f * tween::cubic_out(out);
        list.bordered_rect({mark.x - grown, mark.y - grown, mark.w + 2.0f * grown, mark.h + 2.0f * grown},
                           corner + grown, white.with_alpha(0.0f), 2.0f,
                           t.accent.with_alpha(0.55f * std::sin(3.14159265f * out) * (1.0f - out) * stay));
    }

    // Its name under it, until the mark leaves.
    const float named = tween::cubic_out((opening_ - 0.38f) / 0.45f);
    const float gone = tween::cubic_out((opening_ - reveal) / 0.22f);
    list.push_opacity(named * (1.0f - gone));
    list.push_transform(1.0f, 0.0f, 0.0f, 0.0f, (1.0f - named) * 16.0f - gone * 10.0f);
    {
        const Heavy heavy(c);
        std::string name = bar ? kBuildLabel : "PROSPEROEDEN";
        for (char &ch : name)
            ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
        text(c, name, 960.0f, 706.0f, 40.0f, t.title, Align::center, 12.0f);
    }
    list.pop_transform();
    list.pop_opacity();
}

void Launcher::draw(gfx::DrawList &list)
{
    Canvas c{list, fonts_, textures_, backdrop_, time_};
    backdrop_.draw(list, textures_, 0.0f);
    draw_scrims(c);

    const bool launching = !selected_game_.empty();
    const float zoom =
        launching ? 1.0f + 0.045f * tween::cubic_in_out(launch_.progress()) * motion() : 1.0f;
    list.push_transform(zoom, 960.0f, 540.0f, 0.0f, 0.0f);
    if (transition_.running && !th().top_nav)
    {
        // The old screen leaves toward the rail as the new one arrives from the other side. The
        // rail and the artwork stay where they are.
        const float p = transition_.progress();
        const float e = tween::cubic_in_out(p);
        const float direction = forward_ ? 1.0f : -1.0f;
        list.push_opacity(1.0f - tween::cubic_out(p / 0.55f));
        list.push_transform(1.0f, 0.0f, 0.0f, -direction * 64.0f * e * motion(), 0.0f);
        draw_screen(c, leaving_);
        list.pop_transform();
        list.pop_opacity();
        list.push_opacity(tween::cubic_out((p - 0.2f) / 0.8f));
        list.push_transform(1.0f, 0.0f, 0.0f, direction * 64.0f * (1.0f - e) * motion(), 0.0f);
        draw_screen(c, screen_);
        list.pop_transform();
        list.pop_opacity();
    }
    else
    {
        draw_screen(c, screen_);
    }

    // A game's settings are a page of their own over the Library, beside the rail; its button
    // mapping is a dialog over that page.
    const float opened = tween::clamp01(modal_open_.value);
    const bool mapping_of_game = modal_shown_ == Modal::mapping && mapping_for_game_;
    // Quick settings opened from the game's settings page show over that page.
    const bool quick_on_page = modal_shown_ == Modal::quick && quick_from_page_;
    const bool page = modal_shown_ == Modal::game || modal_shown_ == Modal::mods || modal_shown_ == Modal::cheats ||
                      modal_shown_ == Modal::game_options || mapping_of_game || quick_on_page;
    if (page)
        draw_game_page(c, opened);
    if (!page || opened < 0.99f)
        draw_rail(c);
    draw_clock(c);
    if (th().top_nav && !th().showcase && (screen_ == Screen::home || screen_ == Screen::library))
        draw_home_status(c);
    if (modal_shown_ != Modal::none && (!page || mapping_of_game || quick_on_page))
    {
        // A dialog opened from Nightshade's Settings is drawn in its panel, beside the categories.
        const bool docked = dialog_docked(modal_shown_);
        if (docked)
            list.push_transform(kDockScale, 960.0f, 540.0f, kDockX, kDockY);
        else
            list.rounded_rect(kScreen, 0.0f, th().scrim.with_alpha(0.72f * opened));
        if (modal_shown_ == Modal::mapping)
            draw_mapping(c, opened);
        else if (modal_shown_ == Modal::menu_mapping)
            draw_menu_mapping(c, opened);
        else if (modal_shown_ == Modal::hud)
            draw_hud(c, opened);
        else if (modal_shown_ == Modal::profiles)
            draw_profiles(c, opened);
        else if (modal_shown_ == Modal::update)
            draw_update(c, opened);
        else if (modal_shown_ == Modal::download)
            draw_download(c, opened);
        else if (modal_shown_ == Modal::source)
            draw_choice(c, opened);
        else if (modal_shown_ == Modal::save_sync)
            draw_save_sync(c, opened);
        else if (modal_shown_ == Modal::sync_setup)
            draw_sync_setup(c, opened);
        else if (modal_shown_ == Modal::pairing)
            draw_pairing(c, opened);
        else if (modal_shown_ == Modal::sources)
            draw_sources(c, opened);
        else if (modal_shown_ == Modal::apps)
            draw_apps(c, opened);
        else if (modal_shown_ == Modal::backup)
            draw_backup(c, opened);
        else if (modal_shown_ == Modal::quick)
            draw_quick(c, opened);
        else if (modal_shown_ == Modal::community)
            draw_community(c, opened);
        else if (modal_shown_ == Modal::collections)
            draw_collections(c, opened);
        else if (modal_shown_ == Modal::systems)
            draw_systems(c, opened);
        else if (modal_shown_ == Modal::system_setup)
            draw_system_setup(c, opened);
        else if (modal_shown_ == Modal::game_folders)
            draw_game_folders(c, opened);
        else if (modal_shown_ == Modal::system_game)
            draw_system_game(c, opened);
        else if (modal_shown_ == Modal::cover_art)
            draw_cover_art(c, opened);
        else
            draw_dialog(c, modal_shown_, opened);
        if (docked)
            list.pop_transform();
    }
    list.pop_transform();
    draw_update_notice(c);
    draw_save_sync_notice(c);
    draw_message_popup(c);
    if (launching)
        draw_launch(c);
    // Closing for the update: the screen goes dark over the last moments.
    if (modal_shown_ == Modal::update && update_stage_ == UpdateStage::closing)
    {
        const float dark = tween::cubic_in_out((update_stage_time_ - 2.2f) / 0.8f);
        if (dark > 0.0f)
            list.rounded_rect(kScreen, 0.0f, Color{0.0f, 0.0f, 0.0f, dark});
    }
    // Closing for an app to open (Settings > Apps): the same, sooner.
    if (app_closing_ >= 0.0f)
    {
        const float dark = tween::cubic_in_out((app_closing_ - 0.8f) / 0.7f);
        if (dark > 0.0f)
            list.rounded_rect(kScreen, 0.0f, Color{0.0f, 0.0f, 0.0f, dark});
    }

    if (opening_on_)
    {
        draw_opening(c);
        return;
    }
    // The launcher arrives out of the dark (after the opening it is there already).
    const float arrival = 1.0f - tween::cubic_out(intro_ / (first_start_ ? 0.7f : 0.45f));
    if (arrival > 0.0f)
        list.rounded_rect(kScreen, 0.0f, Color{0.0f, 0.0f, 0.0f, arrival});
}

} // namespace pe::ui
