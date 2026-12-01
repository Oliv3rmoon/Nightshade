#ifndef PE_RUNTIME_PREVIEW
// ProsperoEden - Launcher preview on a PC: draws the real screens to PNG files.
// Copyright (C) 2026 BlackBearReloaded
// SPDX-License-Identifier: GPL-3.0-or-later
//
// usage: pe_preview <ui assets dir> <output dir> [width height]
//        pe_preview <ui assets dir> <output dir> --tour [width height]   (raw RGBA frames on stdout)
// Renders with the launcher's own draw list, shaders and font through Mesa's
// surfaceless EGL (llvmpipe), with sample data in place of the console.

#include "fake_services.hpp"
#include "pe/core/file.hpp"
#include "pe/core/presentation_clock.hpp"
#include "pe/gfx/gl_batch.hpp"
#include "pe/gfx/gl_program.hpp"
#include "pe/gfx/system_fonts.hpp"
#include "pe/ui/launcher.hpp"
#include "pe/ui/compatibility_prompt.hpp"
#include "pe/ui/runtime_launcher.hpp"
#include "pe/ui/video_profiles.hpp"
#include "../../cover_art.h"
#include "../../game_collections_store.h"
#include "../../recent_frames.h"
#include "../../systems/disc_media.h"
#include "../../systems/vita_catalog_fixture.h"

#include <array>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GL/glcorearb.h>

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <fstream>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace
{

using pe::ui::Key;

bool open_context()
{
    auto get_platform_display = reinterpret_cast<PFNEGLGETPLATFORMDISPLAYEXTPROC>(
        eglGetProcAddress("eglGetPlatformDisplayEXT"));
    EGLDisplay display =
        get_platform_display != nullptr ?
            get_platform_display(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, nullptr) :
            eglGetDisplay(EGL_DEFAULT_DISPLAY);
    EGLint major = 0;
    EGLint minor = 0;
    if (display == EGL_NO_DISPLAY || !eglInitialize(display, &major, &minor) ||
        !eglBindAPI(EGL_OPENGL_API))
        return false;
    const EGLint attributes[] = {EGL_CONTEXT_MAJOR_VERSION, 4, EGL_CONTEXT_MINOR_VERSION, 5,
                                 EGL_CONTEXT_OPENGL_PROFILE_MASK,
                                 EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT, EGL_NONE};
    EGLContext context = eglCreateContext(display, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, attributes);
    return context != EGL_NO_CONTEXT &&
           eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, context);
}

struct Stage
{
    pe::host::FakeServices &services;
    pe::ui::Textures &textures;
    pe::ui::Fonts fonts;
    pe::gfx::GlBatch &batch;
    int width;
    int height;
    std::string output;
    std::unique_ptr<pe::ui::Launcher> launcher;
    pe::gfx::DrawList list;
    std::vector<unsigned char> pixels;
    bool tour = false;
    bool ok = true;
    std::vector<pe::audio::Cue> heard;

    void restart(bool first_start = false)
    {
        launcher = std::make_unique<pe::ui::Launcher>(services, textures, fonts, first_start);
    }
    void frame()
    {
        launcher->update(1.0f / 60.0f);
        for (pe::audio::Cue cue : launcher->take_cues())
            heard.push_back(cue);
        if (tour)
            emit();
    }
    void wait(float seconds)
    {
        for (int i = 0; i < static_cast<int>(seconds * 60.0f + 0.5f); ++i)
            frame();
    }
    void press(std::initializer_list<Key> keys, float pause = 0.0f)
    {
        for (Key key : keys)
        {
            launcher->press(key);
            frame();
            if (pause > 0.0f)
                wait(pause);
        }
    }
    // The sections from the home screen: R1 goes to the next one, L1 to the one before. With
    // the section tabs at the top (Slate's layout, and Nightshade's) the Library is the home
    // screen's grid, Right from its game panel, and has no tab: R1 goes on to Multiplayer.
    void library()
    {
        if (!pe::ui::th().top_nav)
        {
            press({Key::r1});
            return;
        }
        // Right goes onto the grid once the games are listed, which the launcher reads after a
        // start on a thread of its own: the focus sound says it went.
        for (int tries = 0; tries < 600; ++tries)
        {
            const std::size_t before = heard.size();
            press({Key::right});
            if (std::find(heard.begin() + static_cast<std::ptrdiff_t>(before), heard.end(),
                          pe::audio::Cue::focus) != heard.end())
            {
                // The recent games' column lies between the game's panel and the grid.
                if (launcher->home_recents_focused())
                    press({Key::right});
                return;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        std::fprintf(stderr, "warning: the home screen's grid did not take the focus\n");
    }
    void multiplayer()
    {
        if (pe::ui::th().top_nav)
            press({Key::r1});
        else
            press({Key::r1, Key::r1});
    }
    void settings()
    {
        press({Key::l1, Key::l1}); // past About, the last section
    }
    // Where things lie four to a row (the Library's covers, the Settings tiles): from the one at
    // `from` to the one at `to`, down or up first, then along the row.
    void walk(int from, int to, int columns = 4)
    {
        for (int row = from / columns; row < to / columns; ++row)
            press({Key::down});
        for (int row = from / columns; row > to / columns; --row)
            press({Key::up});
        for (int column = from % columns; column < to % columns; ++column)
            press({Key::right});
        for (int column = from % columns; column > to % columns; --column)
            press({Key::left});
    }
    // The Settings rows: tiles four to a row, or a list one to a row in a theme that shows
    // Settings as a list (Slate's layout, and Nightshade's).
    void walk_settings(int from, int to)
    {
        walk(from, to, pe::ui::th().list_settings ? 1 : 4);
    }
    void render()
    {
        list.clear();
        launcher->draw(list);
        batch.sync_font_texture(fonts.texture, *fonts.font);
        glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        batch.draw(list, pe::gfx::fit_viewport(width, height), width, height);
        glReadPixels(0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
    }
    // One frame of the tour, top row first, to stdout.
    void emit()
    {
        render();
        const std::size_t stride = static_cast<std::size_t>(width) * 4;
        for (int y = height - 1; y >= 0; --y)
            std::fwrite(pixels.data() + static_cast<std::size_t>(y) * stride, 1, stride, stdout);
    }
    void shoot(const char *name)
    {
        if (tour)
            return;
        render();
        const std::string path = output + "/" + name + ".png";
        if (std::strcmp(name, "C00-switch-cover-art") == 0 || std::strcmp(name, "C05-cover-without-title-metadata") == 0) {
            const auto viewport = pe::gfx::fit_viewport(width, height);
            int ink = 0;
            for (int y = 250; y < 268; ++y) for (int x = 1190; x < 1250; ++x) {
                const int px = static_cast<int>(x * viewport.scale + viewport.offset_x);
                const int py = height - 1 - static_cast<int>(y * viewport.scale + viewport.offset_y);
                const auto at = (static_cast<std::size_t>(py) * width + px) * 4;
                if (std::max({pixels[at], pixels[at+1], pixels[at+2]}) > 110) ++ink;
            }
            if (ink < 40) { std::fprintf(stderr, "error: cover status label did not render (%d bright pixels)\n", ink); ok = false; }
        }
        const bool written =
            stbi_write_png(path.c_str(), width, height, 4, pixels.data(), width * 4) != 0;
        std::fprintf(stderr, "%s: %zu instances, %zu draw calls, GL error 0x%x%s\n", name,
                     list.instances().size(), batch.last_draw_calls(), glGetError(),
                     written ? "" : " (not written)");
        ok = ok && written;
    }
};

void pictures(Stage &s)
{
    // The opening: the console's launch picture, the mark over it, the picture leaving; then
    // home, as it settles.
    s.restart(true);
    s.frame();
    s.shoot("00a-opening-picture");
    s.wait(0.36f);
    s.shoot("00b-opening-mark-coming");
    s.wait(0.50f);
    s.shoot("00c-opening-mark");
    s.wait(0.42f);
    s.shoot("00d-opening-leaving");
    s.wait(0.28f);
    s.shoot("00-arriving");
    s.wait(3.0f);
    s.shoot("01-home");
    s.press({Key::right});
    s.wait(0.6f);
    s.shoot("02-home-details-focus");
    // Nightshade's and Slate's home: Right from the game's panel is the recent games' column, and
    // the panel shows the recent game focused there.
    if (pe::ui::th().minimal_home)
    {
        // The column shows once the games are listed (read on a thread of their own).
        for (int tries = 0; tries < 600 && !s.launcher->home_recents_focused(); ++tries)
        {
            s.press({Key::left});
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
            s.press({Key::right});
        }
        if (!s.launcher->home_recents_focused())
        {
            std::fprintf(stderr, "error: Right from the home screen's panel did not reach the recent games\n");
            s.ok = false;
        }
        s.press({Key::down});
        s.wait(0.6f);
        s.shoot("02b-home-recents-second");
        s.press({Key::up});
    }
    s.press({Key::down, Key::right});
    s.wait(0.6f);
    s.shoot("03-home-recent-focus");
    // The game's settings from the home screen (Triangle), and back to it.
    s.press({Key::up, Key::triangle});
    s.wait(0.9f);
    s.shoot("04c-home-game-settings");
    s.press({Key::circle});
    s.wait(0.9f);
    s.shoot("04d-home-after-game-settings");
    s.press({Key::down, Key::right});
    // Triangle on a recent game: that game's settings, and back to it.
    s.press({Key::triangle});
    s.wait(0.9f);
    s.shoot("04e-home-recent-game-settings");
    s.press({Key::circle});
    s.wait(0.9f);
    s.shoot("04f-home-after-recent-game-settings");
    // Left from the screen's edge: the rail opens with its sections' names.
    s.press({Key::up, Key::left});
    s.wait(0.6f);
    s.shoot("04-home-rail");
    s.press({Key::down, Key::down, Key::down});
    s.wait(0.6f);
    s.shoot("04b-rail-settings");

    // Library.
    s.restart();
    s.wait(1.0f);
    s.library();
    s.wait(0.14f);
    s.shoot("05-opening-library");
    s.wait(1.2f);
    s.shoot("06-library");
    s.walk(0, 9);
    s.wait(0.8f);
    s.shoot("07-library-scrolled");
    // The Library's Mods switch: all of this game's mods off, and on again.
    s.press({Key::square});
    s.wait(0.6f);
    s.shoot("44-library-mods-off");
    s.press({Key::square});
    s.wait(0.6f);
    s.shoot("45-library-mods-on");
    // Quick settings (Options): Play, Start in safe mode, the video profile and the common video
    // settings. A profile chosen there is the game's own; back to Settings' again.
    s.press({Key::options});
    s.wait(0.8f);
    s.shoot("Q0-quick-settings");
    s.press({Key::down, Key::down});
    s.wait(0.5f);
    s.shoot("Q1-quick-profile");
    s.press({Key::right});
    s.wait(0.5f);
    s.shoot("Q2-quick-profile-minimum");
    {
        const pe::ui::GameSettings game = s.services.game_settings(0);
        if (game.resolution != 1 || game.filter != 1 || game.performance[2] != 1 || game.performance[1] != 1 ||
            game.frame_gen != 0 || game.post_processing != 0)
        {
            std::fprintf(stderr, "error: Quick settings' Minimum did not reach the game's settings\n");
            s.ok = false;
        }
    }
    s.press({Key::left});
    s.wait(0.3f);
    if (!pe::ui::game_follows_profile(s.services.game_settings(0), 0))
    {
        std::fprintf(stderr, "error: Quick settings' Default did not give the profile back to Settings\n");
        s.ok = false;
    }
    s.press({Key::down, Key::down, Key::down, Key::down});
    s.wait(0.5f);
    s.shoot("Q3-quick-overlay");
    s.press({Key::circle});
    s.wait(0.6f);
    s.press({Key::triangle});
    s.wait(0.8f);
    s.shoot("09-game-settings");
    // Quick settings over the game's settings page, and back to it.
    s.press({Key::options});
    s.wait(0.6f);
    s.shoot("Q4-quick-over-page");
    s.press({Key::circle});
    s.wait(0.6f);
    // The console mode, the first of its kinds: handheld for this game.
    s.press({Key::right});
    s.wait(0.6f);
    s.shoot("08-game-handheld");
    // The game's own Video: a renderer of its own, then the output's refresh rate.
    s.press({Key::down, Key::cross});
    s.wait(0.6f);
    s.shoot("49-game-video");
    // Its video profile, the Video category's first row: High for this game, then back to Settings'.
    s.press({Key::right, Key::right, Key::right});
    s.wait(0.6f);
    s.shoot("49b-game-profile-high");
    {
        const pe::ui::GameSettings game = s.services.game_settings(0);
        if (game.resolution != 3 || game.filter != 2 || game.astc != 0 || game.performance[2] != 0 ||
            pe::ui::game_profile_of(game, s.services.preferences(), 0) != 2)
        {
            std::fprintf(stderr, "error: the game's High profile did not reach its settings\n");
            s.ok = false;
        }
        // A setting of the profile's changed by hand: the profile is Custom.
        pe::ui::GameSettings changed = game;
        changed.resolution = 5;  // 3x: High's 1.5x and Ultra's 2x are tiers of their own
        if (pe::ui::game_profile_of(changed, s.services.preferences(), 0) != pe::ui::kCustomProfile)
        {
            std::fprintf(stderr, "error: a changed profile did not read as Custom\n");
            s.ok = false;
        }
    }
    s.press({Key::left, Key::left, Key::left});
    s.wait(0.3f);
    s.press({Key::down, Key::right});
    s.wait(0.6f);
    s.shoot("10-game-settings-changed");
    // ASTC textures at full quality says what it costs; then back to what Settings has.
    s.press({Key::down, Key::down, Key::down, Key::right, Key::right});
    s.wait(0.6f);
    s.shoot("100-game-astc");
    s.press({Key::right, Key::down, Key::right, Key::right});
    s.wait(0.6f);
    s.shoot("40-game-refresh");
    // Its own Performance: Compile ahead switched on for this game only.
    s.press({Key::circle, Key::down, Key::cross, Key::right, Key::right});
    s.wait(0.6f);
    s.shoot("50-game-performance");
    // Its own speed limit, the row after the switches: 100%, 150%, then 200%.
    s.press({Key::down, Key::down, Key::down, Key::down, Key::down, Key::down, Key::down, Key::down});
    s.press({Key::right, Key::right, Key::right});
    s.wait(0.6f);
    s.shoot("50b-game-speed-limit");
    // Its own memory, the row after the speed limit: 4 GiB for this game.
    s.press({Key::down, Key::right});
    s.wait(0.6f);
    s.shoot("50c-game-memory");
    if (s.services.game_settings(0).memory_layout != 0)
    {
        std::fprintf(stderr, "error: the game's own memory did not reach its settings\n");
        s.ok = false;
    }
    // Its own Controls: a button mapping of its own, and A moved to another button.
    s.press({Key::circle, Key::down, Key::down, Key::cross, Key::down, Key::right});
    s.wait(0.6f);
    s.shoot("51-game-controls");
    s.press({Key::cross, Key::right});
    s.wait(0.6f);
    s.shoot("52-game-mapping");
    {
        const pe::ui::GameSettings game = s.services.game_settings(0);
        if (game.renderer != 0 || game.refresh != 1 || game.performance[0] != 1 || game.speed_limit != 2 ||
            !game.own_mapping ||
            game.mapping[0] != 2 || game.mapping[3] != 1)
        {
            std::fprintf(stderr, "error: the game's own settings did not reach the settings\n");
            s.ok = false;
        }
    }
    // Back in the game's settings: the kinds it changed say how many.
    s.press({Key::circle, Key::circle});
    s.wait(0.6f);
    s.shoot("53-game-settings-changed");
    // Its own System: the RNG seed switched on, then typed on the keyboard. A text that is no
    // seed and a cancelled keyboard leave it as it was; Left takes the seed away again.
    {
        // The keyboard answers on a thread of its own: it is given a moment before the frames
        // that take its answer.
        const auto type = [&s](std::optional<std::int64_t> answer) {
            s.services.typed_seed = answer;
            s.press({Key::cross});
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            s.wait(0.4f);
        };
        const auto seed = [&s] { return s.services.game_settings(0).rng_seed; };
        s.press({Key::down, Key::cross});
        s.wait(0.6f);
        s.shoot("D0-game-system");
        s.press({Key::right});
        const bool switched_on = seed() == 0;
        type(1234);
        s.shoot("D1-game-system-seed");
        const bool typed = seed() == 1234;
        type(-1);
        s.shoot("D2-game-system-not-a-seed");
        type(std::nullopt);
        const bool kept = seed() == 1234;
        s.press({Key::left});
        if (!switched_on || !typed || !kept || seed() != -1)
        {
            std::fprintf(stderr, "error: the game's RNG seed did not follow what was chosen and typed\n");
            s.ok = false;
        }
        s.press({Key::circle});
        s.wait(0.6f);
    }
    // The game's mods: the row, the list, one switched on, and a game that has none.
    s.press({Key::down, Key::down});
    s.wait(0.6f);
    s.shoot("35-game-mods-row");
    s.press({Key::cross});
    s.wait(0.6f);
    s.shoot("36-mods");
    s.press({Key::down, Key::cross});
    s.wait(0.4f);
    s.shoot("37-mods-switched");
    s.services.has_mods = false;
    s.press({Key::circle, Key::cross});
    s.wait(0.6f);
    s.shoot("38-mods-none");
    s.press({Key::square});
    s.wait(0.4f);
    s.shoot("39-mods-folder-made");
    s.services.has_mods = true;
    // The game's cheats: the row, the list with the switch for all of them first, one frame rate
    // taking the other's place, all of them off, and a game that has none.
    s.press({Key::circle, Key::down});
    s.wait(0.6f);
    s.shoot("46-game-cheats-row");
    s.press({Key::cross});
    s.wait(0.6f);
    s.shoot("46b-cheats");
    s.press({Key::down, Key::down, Key::cross});
    s.wait(0.4f);
    s.shoot("46c-cheats-chosen");
    s.press({Key::up, Key::up, Key::cross});
    s.wait(0.4f);
    s.shoot("46d-cheats-off");
    s.press({Key::cross});
    s.services.has_mods = false;
    s.press({Key::circle, Key::cross});
    s.wait(0.6f);
    s.shoot("46e-cheats-none");
    s.services.has_mods = true;
    s.press({Key::circle, Key::down});
    s.wait(0.6f);
    s.shoot("32-game-save-data");
    s.press({Key::cross});
    s.wait(0.4f);
    s.shoot("33-game-save-asked");
    s.press({Key::square});
    s.wait(0.4f);
    s.shoot("34-game-save-exported");
    s.press({Key::circle});
    s.wait(0.3f);
    s.press({Key::cross});
    s.wait(0.16f);
    s.shoot("11-launching");
    s.wait(0.12f);
    s.shoot("11b-launching-arrived");
    s.wait(0.32f);
    s.shoot("12-launching-late");

    // A newer release the app cannot install itself: the notification at the top right, for ten
    // seconds.
    s.restart();
    s.wait(1.0f);
    s.services.update_version = "v1.000.060";
    s.services.update_installable = false;
    s.wait(1.2f);
    s.shoot("58-update-notice");
    s.wait(9.5f);
    s.shoot("59-update-notice-gone");
    s.services.update_installable = true;

    // One it can: the offer when the app opens, then the install (a step per frame in the
    // preview: 40 preparing, 360 downloading, 120 unpacking).
    s.services.update_version = "v1.000.060";
    s.restart(true);
    s.wait(2.6f);
    s.shoot("70-update-offer");
    s.press({Key::right, Key::right});
    s.wait(0.4f);
    s.shoot("71-update-offer-skip");
    s.press({Key::left, Key::left, Key::cross});
    s.wait(0.3f);
    s.shoot("72-update-preparing");
    s.wait(3.2f);
    s.shoot("73-update-downloading");
    s.wait(3.5f);
    s.shoot("74-update-unpacking");
    s.wait(2.2f);
    s.shoot("75-update-ready");
    s.wait(0.9f);
    s.shoot("76-update-ready-late");
    // Cancelled while it downloads: the dialog closes, nothing changed.
    s.services.update_version = "v1.000.060";
    s.restart(true);
    s.wait(2.6f);
    s.press({Key::cross});
    s.wait(1.5f);
    s.press({Key::circle});
    s.wait(0.1f);
    s.shoot("77-update-cancelling");
    s.wait(1.0f);
    s.shoot("78-update-cancelled");
    // A failure: what went wrong, and Try again or Close.
    s.services.update_version = "v1.000.060";
    s.services.update_fails = true;
    s.restart(true);
    s.wait(2.6f);
    s.press({Key::cross});
    s.wait(7.4f);
    s.shoot("79-update-failed");
    s.services.update_fails = false;

    // The release notes: What's new on the offer opens them; they scroll a few lines at a time
    // (Up/Down) or a page (L1/R1), give a little at the end, and Circle goes back to the offer.
    s.services.update_version = "v1.000.060";
    s.restart(true);
    s.wait(2.6f);
    s.press({Key::right});
    s.wait(0.4f);
    s.shoot("80-update-offer-whats-new");
    s.press({Key::cross});
    s.wait(0.12f);
    s.shoot("81-update-notes-opening");
    s.wait(1.0f);
    s.shoot("82-update-notes");
    s.press({Key::down, Key::down}, 0.15f);
    s.wait(0.6f);
    s.shoot("83-update-notes-scrolled");
    s.press({Key::r1, Key::r1, Key::r1}, 0.15f);
    s.wait(0.7f);
    s.shoot("84-update-notes-end");
    s.press({Key::down});
    s.wait(0.05f);
    s.shoot("85-update-notes-end-give");
    s.press({Key::right});
    s.wait(0.4f);
    s.shoot("86-update-notes-back-button");
    s.press({Key::circle});
    s.wait(0.5f);
    s.shoot("87-update-offer-after-notes");
    // A release without notes: two buttons, as before.
    const std::string notes = s.services.update_notes;
    s.services.update_notes.clear();
    s.services.update_version = "v1.000.060";
    s.restart(true);
    s.wait(2.6f);
    s.shoot("88-update-offer-no-notes");
    // Notes the catalog cut short end with where the rest is.
    s.services.update_notes = notes;
    s.services.update_notes_truncated = true;
    s.services.update_version = "v1.000.060";
    s.restart(true);
    s.wait(2.6f);
    s.press({Key::triangle});
    s.wait(1.2f);
    // (The preview draws only when it takes a picture; the notes are laid out when first drawn.)
    s.shoot("89-update-notes-truncated");
    s.press({Key::r1, Key::r1, Key::r1, Key::r1}, 0.15f);
    s.wait(0.8f);
    s.shoot("89-update-notes-truncated-end");
    s.services.update_notes_truncated = false;

    // A test build (Settings > Diagnostics > Test builds): the dialog says so, with its title on
    // GitHub; one without a title names its version as any update does; the notification says so.
    s.services.update_test_build = true;
    s.services.update_title = "Nightshade v1.000.061 (test release)";
    s.services.update_version = "v1.000.061";
    s.restart(true);
    s.wait(2.6f);
    s.shoot("89b-update-offer-test-build");
    s.services.update_title.clear();
    s.services.update_version = "v1.000.061";
    s.restart(true);
    s.wait(2.6f);
    s.shoot("89c-update-offer-test-build-untitled");
    s.restart();
    s.wait(1.0f);
    s.services.update_installable = false;
    s.services.update_version = "v1.000.061";
    s.wait(1.2f);
    s.shoot("89d-update-notice-test-build");
    s.wait(9.5f);
    s.services.update_installable = true;
    s.services.update_test_build = false;

    // Update notices off (Settings > Diagnostics): the check runs, but the app opens without the
    // offer; About names the newer version.
    {
        pe::ui::Preferences quiet = s.services.preferences();
        quiet.update_notices = false;
        s.services.set_preferences(quiet);
        s.services.update_version = "v1.000.060";
        s.restart(true);
        s.heard.clear();
        s.wait(2.6f);
        s.shoot("70b-update-notices-off");
        const bool offered =
            std::find(s.heard.begin(), s.heard.end(), pe::audio::Cue::notify) != s.heard.end();
        if (offered || !s.services.update_version.empty())
        {
            std::fprintf(stderr, "error: the update offer showed with Update notices off\n");
            s.ok = false;
        }
        s.press({Key::l1}); // About, the last section
        s.wait(1.0f);
        s.shoot("70c-update-notices-off-about");
        quiet.update_notices = true;
        s.services.set_preferences(quiet);
    }

    // A game's file taken away while the menu shows it: within a moment it leaves the home screen
    // (another recent game takes its place) and the Library.
    s.restart();
    s.wait(1.0f);
    for (const pe::ui::Game &game : s.services.games())
        if (game.name == "Echoes of the Valley")
            s.services.removed.push_back(game.file);
    s.wait(2.5f);
    s.shoot("56-home-game-removed");
    s.library();
    s.wait(1.2f);
    s.shoot("57-library-game-removed");
    s.services.removed.clear();

    // Settings and its dialogs.
    s.restart();
    s.wait(1.0f);
    s.settings();
    s.wait(1.0f);
    s.shoot("13-settings");
    // Profiles, the first category: a new one, playing as it, and taking it off the list again.
    s.press({Key::cross});
    s.wait(0.8f);
    s.shoot("60-profiles");
    // The highlight follows the selection (it glides: the picture is taken once it has arrived).
    s.press({Key::down});
    s.wait(0.6f);
    s.shoot("60b-profiles-moved");
    s.press({Key::up});
    s.wait(0.2f);
    s.press({Key::down, Key::cross});
    s.wait(0.6f);
    s.shoot("61-profile-added");
    s.press({Key::cross});
    s.wait(0.6f);
    s.shoot("62-profile-playing");
    {
        const std::vector<pe::ui::Profile> people = s.services.profiles();
        bool reached = people.size() == 2 && !people[0].playing && people[1].playing;
        // The one that is playing cannot be taken off the list; the other one can, asked twice.
        s.press({Key::square, Key::square});
        reached = reached && s.services.profiles().size() == 2;
        s.press({Key::up, Key::cross, Key::down, Key::square});
        s.wait(0.6f);
        s.shoot("63-profile-remove-asked");
        reached = reached && s.services.profiles().size() == 2;
        s.press({Key::square});
        reached = reached && s.services.profiles().size() == 1 && s.services.profiles()[0].playing;
        if (!reached)
        {
            std::fprintf(stderr, "error: the profiles did not reach the services\n");
            s.ok = false;
        }
    }
    s.press({Key::circle});
    s.walk_settings(0, 1);
    s.press({Key::cross});
    s.wait(0.8f);
    s.shoot("14-video");
    // The video profile, Video's first row: High, and back to Recommended, a new install's.
    s.press({Key::right});
    s.wait(0.6f);
    s.shoot("14b-video-profile-high");
    {
        const pe::ui::Preferences p = s.services.preferences();
        if (p.resolution != 3 || p.filter != 2 || pe::ui::profile_of(p) != 2)
        {
            std::fprintf(stderr, "error: Settings' High profile did not reach the settings\n");
            s.ok = false;
        }
    }
    s.press({Key::left});
    s.wait(0.3f);
    if (pe::ui::profile_of(s.services.preferences()) != pe::ui::kRecommendedProfile)
    {
        std::fprintf(stderr, "error: Settings' profile did not go back to Recommended\n");
        s.ok = false;
    }
    s.press({Key::down, Key::down, Key::right});
    s.wait(0.6f);
    s.shoot("15-video-saved");
    // ASTC textures at full quality says what it costs; then back to compressed.
    s.press({Key::down, Key::down, Key::down, Key::right});
    s.wait(0.6f);
    s.shoot("99-video-astc");
    s.press({Key::right, Key::down, Key::right});
    s.wait(0.6f);
    s.shoot("41-video-refresh");
    // The seventh row: the list scrolls to it.
    s.press({Key::down});
    s.wait(0.6f);
    s.shoot("43-video-overlay");
    // Overlay options: the frame-time window, memory pressure and shader building are the last
    // three of its switches (Up from the first goes round to them).
    s.press({Key::down, Key::cross});
    s.wait(0.6f);
    s.press({Key::up, Key::up, Key::up});
    s.wait(0.6f);
    s.shoot("43b-overlay-new-pieces");
    s.press({Key::circle});
    s.wait(0.4f);
    // Performance: seven switches, four of them showing. Reactive flushing starts on, the
    // others off, and a press on each one reaches the settings.
    s.press({Key::circle});
    s.walk_settings(1, 2);
    s.press({Key::cross});
    s.wait(0.8f);
    s.shoot("46-performance");
    {
        const auto states = [&s]
        {
            const pe::ui::Preferences p = s.services.preferences();
            return std::array<bool, 8>{p.block_list, p.async_shaders, p.fast_gpu, p.unsafe_cpu,
                                       p.unsafe_dma, p.reactive_flushing, p.skip_invalidation, p.compact_memory};
        };
        const std::array<bool, 8> start = states();
        bool reached = start == std::array<bool, 8>{false, false, false, false, false, true, false, false};
        for (std::size_t row = 0; row < start.size(); ++row)
        {
            if (row != 0)
                s.press({Key::down});
            s.press({Key::cross});
            std::array<bool, 8> expected = start;
            for (std::size_t changed = 0; changed <= row; ++changed)
                expected[changed] = !start[changed];
            reached = reached && states() == expected;
            if (row == 2)
            {
                s.wait(0.6f);
                s.shoot("47-performance-changed");
            }
        }
        // The eighth row: the list scrolled to it.
        s.wait(0.6f);
        s.shoot("48-performance-scrolled");
        if (!reached)
        {
            std::fprintf(stderr, "error: the Performance switches did not reach the settings\n");
            s.ok = false;
        }
        // The row after the switches: how fast a game may run. Right goes up a step, left from
        // 100% wraps to Unlimited, and each choice reaches the settings.
        s.press({Key::down});
        s.wait(0.4f);
        s.press({Key::right});
        s.wait(0.4f);
        s.shoot("48b-performance-speed-limit");
        const int faster = s.services.preferences().speed_limit;
        s.press({Key::left, Key::left});
        s.wait(0.4f);
        s.shoot("48c-performance-speed-unlimited");
        const int unlimited = s.services.preferences().speed_limit;
        s.press({Key::right});
        s.wait(0.4f);
        if (faster != 1 || unlimited != 4 || s.services.preferences().speed_limit != 0)
        {
            std::fprintf(stderr, "error: the speed limit did not reach the settings\n");
            s.ok = false;
        }
        // The last row: the memory a game's console is told it has. Left and right move over the
        // layouts, and the choice reaches the settings file the launcher writes.
        s.press({Key::down});
        s.wait(0.4f);
        s.press({Key::right});
        s.wait(0.4f);
        s.shoot("49-performance-memory");
        if (s.services.preferences().memory_layout != 1)
        {
            std::fprintf(stderr, "error: the console memory did not reach the settings\n");
            s.ok = false;
        }
        s.press({Key::right});
        s.wait(0.4f);
        if (s.services.preferences().memory_layout != 2)
        {
            std::fprintf(stderr, "error: the console memory did not go past 6 GiB\n");
            s.ok = false;
        }
        // The last of them wraps to the first, which is what a game's console really has.
        s.press({Key::right});
        s.wait(0.4f);
        if (s.services.preferences().memory_layout != 0)
        {
            std::fprintf(stderr, "error: the console memory did not wrap to 4 GiB\n");
            s.ok = false;
        }
    }
    s.press({Key::circle});
    s.walk_settings(2, 3);
    s.press({Key::cross});
    s.wait(0.8f);
    s.shoot("16-audio");
    s.press({Key::circle});
    s.walk_settings(3, 4);
    s.press({Key::cross});
    s.wait(0.8f);
    s.shoot("17-controls");
    // The vibration's strength: a quarter less, and back.
    s.press({Key::down, Key::left});
    s.wait(0.4f);
    s.shoot("17-controls-strength");
    if (s.services.preferences().vibration_strength != 75 || s.services.last_pulse != 75 || s.services.pulses != 1)
    {
        std::fprintf(stderr, "error: the vibration strength did not reach the settings or the controller\n");
        s.ok = false;
    }
    s.press({Key::right});
    // The button mapping: B moved to Circle takes A's place (A gets Cross), then all back.
    s.press({Key::down});
    s.wait(0.4f);
    s.shoot("54-controls-mapping-row");
    s.press({Key::cross, Key::down, Key::right});
    s.wait(0.6f);
    s.shoot("55-mapping");
    const pe::ui::ButtonMapping moved = s.services.preferences().mapping;
    s.press({Key::square});
    s.wait(0.4f);
    if (moved[0] != 0 || moved[1] != 1 || s.services.preferences().mapping != pe::ui::kDefaultMapping)
    {
        std::fprintf(stderr, "error: the button mapping did not reach the settings\n");
        s.ok = false;
    }
    s.press({Key::circle});
    s.wait(0.4f);
    s.press({Key::circle});
    s.walk_settings(4, 5);
    s.press({Key::cross});
    s.wait(0.8f);
    s.shoot("30-accessibility");
    s.press({Key::down, Key::down});
    s.wait(0.6f);
    s.shoot("31-accessibility-motion");
    s.press({Key::circle});
    s.walk_settings(5, 6);
    s.press({Key::cross});
    s.wait(0.8f);
    s.shoot("18-diagnostics");
    s.press({Key::down});
    s.wait(0.6f);
    s.shoot("18b-diagnostics-logs-at-once");
    // Update notices: off and back on, saved each time.
    s.press({Key::down});
    s.wait(0.6f);
    s.shoot("18c-diagnostics-update-notices");
    s.press({Key::right});
    s.wait(0.4f);
    s.shoot("18d-diagnostics-update-notices-off");
    const bool notices_off = !s.services.preferences().update_notices;
    s.press({Key::right});
    s.wait(0.4f);
    if (!notices_off || !s.services.preferences().update_notices)
    {
        std::fprintf(stderr, "error: the Update notices switch did not reach the settings\n");
        s.ok = false;
    }
    // Test builds: off until switched on, then on and back off, saved each time.
    s.press({Key::down});
    s.wait(0.6f);
    s.shoot("18k-diagnostics-test-builds");
    const bool tests_were_off = !s.services.preferences().test_builds;
    s.press({Key::right});
    s.wait(0.4f);
    s.shoot("18l-diagnostics-test-builds-on");
    const bool tests_on = s.services.preferences().test_builds;
    s.press({Key::right});
    s.wait(0.4f);
    if (!tests_were_off || !tests_on || s.services.preferences().test_builds)
    {
        std::fprintf(stderr, "error: the Test builds switch did not reach the settings\n");
        s.ok = false;
    }
    // Back up to USB, Diagnostics' fifth row: the drives and the size, a backup copying and done,
    // one on a drive that fills up, a cancel; then back to Diagnostics on its row.
    s.press({Key::down});
    s.wait(0.6f);
    s.shoot("18e-diagnostics-backup");
    s.press({Key::cross});
    s.wait(0.8f);
    s.shoot("18f-backup");
    if (s.services.backups_refreshed < 1)
    {
        std::fprintf(stderr, "error: Back up to USB did not look for the drives\n");
        s.ok = false;
    }
    s.press({Key::cross});
    s.wait(2.5f);
    s.shoot("18g-backup-copying");
    for (int frame = 0; frame < 1200 && s.services.backup_steps >= 0; ++frame)
        s.frame();
    s.wait(0.5f);
    s.shoot("18h-backup-done");
    if (s.services.backups_made != 1)
    {
        std::fprintf(stderr, "error: the backup did not finish\n");
        s.ok = false;
    }
    s.press({Key::down});
    s.services.backup_full = true;
    s.press({Key::cross});
    for (int frame = 0; frame < 1200 && s.services.backup_steps >= 0; ++frame)
        s.frame();
    s.wait(0.5f);
    s.shoot("18i-backup-drive-full");
    s.press({Key::left}); // closes the card
    s.services.backup_full = false;
    s.press({Key::cross});
    s.wait(1.5f);
    s.press({Key::circle});
    for (int frame = 0; frame < 1200 && s.services.backup_steps >= 0; ++frame)
        s.frame();
    s.wait(0.3f);
    s.shoot("18j-backup-cancelled");
    if (s.services.backups_made != 1 || !s.services.backup_cancelled)
    {
        std::fprintf(stderr, "error: the backup was not cancelled\n");
        s.ok = false;
    }
    s.press({Key::circle});
    s.wait(0.4f);
    s.press({Key::circle});
    s.walk_settings(6, 7);
    s.press({Key::cross});
    s.wait(1.0f);
    s.shoot("19-game-files");
    s.press({Key::down, Key::down, Key::triangle});
    s.wait(0.6f);
    s.shoot("20-game-files-saved");
    s.press({Key::circle});
    s.wait(0.5f);
    s.press({Key::l1}); // Multiplayer: the section before Settings
    s.wait(1.0f);
    s.shoot("B0-multiplayer-choice");
    s.press({Key::cross});
    s.wait(0.8f);
    s.shoot("B1-public-rooms");
    const auto check_room = [&](bool condition, const char* label) {
        if (!condition) { std::fprintf(stderr, "Room preview failed: %s\n", label); s.ok = false; }
    };
    s.press({Key::down, Key::down, Key::down, Key::cross});
    check_room(s.services.room.phase == Eden::Multiplayer::Phase::Idle, "incompatible join blocked");
    s.shoot("B2-public-incompatible");
    s.press({Key::up, Key::cross}); // Password dialog cancelled by preview service.
    s.shoot("B3-public-password-cancelled");
    s.wait(0.8f);
    check_room(s.services.last_room_connection.host.empty(), "cancelled password does not join");
    s.press({Key::up, Key::cross});
    s.wait(0.8f);
    check_room(s.services.last_room_connection.host == "192.0.2.1", "selected endpoint");
    check_room(s.services.last_room_connection.password.empty(), "private password isolated");
    check_room(s.services.saved_room.host == "127.0.0.1" && s.services.saved_room.port == 24872 &&
               s.services.saved_room.password == "private-secret", "public join keeps the saved private room");
    s.press({Key::square, Key::circle});
    s.press({Key::down, Key::cross});
    s.wait(0.8f);
    s.shoot("C0-multiplayer-offline");
    s.press({Key::down, Key::down, Key::down, Key::down, Key::cross});
    s.wait(0.8f);
    s.shoot("C1-multiplayer-connecting");
    if (s.services.room.phase != Eden::Multiplayer::Phase::Connecting) s.ok = false;
    s.services.room = {Eden::Multiplayer::Phase::Connected, "", "Friends' room",
        {"PlayerPS5 - Kart Carnival Deluxe (3.0.3)", "Desktop player - Kart Carnival Deluxe (3.0.3)"}};
    s.wait(0.8f);
    s.shoot("C2-multiplayer-connected");
    s.press({Key::circle, Key::down, Key::cross});
    s.shoot("C2a-private-while-connected");
    for (int i = 3; i <= 16; ++i) s.services.room.members.push_back("Player " + std::to_string(i));
    s.wait(0.2f);
    for (int i = 0; i < 20; ++i) s.press({Key::down});
    s.shoot("C2b-multiplayer-members-bottom");
    s.services.room.members.resize(2);
    s.wait(0.2f);
    s.shoot("C2c-multiplayer-members-shrink");
    s.press({Key::cross});
    if (s.services.room.phase != Eden::Multiplayer::Phase::Idle) s.ok = false;
    s.services.room = {Eden::Multiplayer::Phase::Failed, "Connection lost. Check your internet connection, then rejoin the room before restarting Local Wireless in the game.", {}, {}};
    s.wait(0.8f);
    s.shoot("C3-multiplayer-lost");
    s.services.room.error = "Room join timed out. The server connection opened, but room acceptance did not finish. Retry; if it repeats, ask the host to check the server log.";
    s.wait(7.0f); // Failure remains visible after transient notices expire.
    s.shoot("C3a-private-timeout");
    check_room(s.services.room.phase == Eden::Multiplayer::Phase::Failed, "failure persists");
    s.press({Key::circle});
    s.shoot("C3b-choice-timeout");
    s.press({Key::cross});
    s.wait(0.8f);
    s.shoot("C3c-public-timeout");
    s.services.room.error = "Incorrect password. Enter the room password again; it is case-sensitive.";
    s.wait(0.8f);
    s.shoot("C3d-public-password");
    s.press({Key::circle, Key::down, Key::cross});
    s.press({Key::square});
    s.wait(0.5f);
    if (s.services.room.phase != Eden::Multiplayer::Phase::Idle) s.ok = false;
    s.press({Key::circle, Key::r1}); // back to Settings, where Game files still has the highlight
    s.wait(1.0f);
    s.walk_settings(7, 10);
    s.press({Key::cross});
    s.wait(1.0f);
    s.shoot("21-language");
    s.press({Key::down, Key::down, Key::down, Key::down, Key::down, Key::down, Key::down,
             Key::down, Key::down, Key::cross});
    s.wait(0.8f);
    s.shoot("22-language-chosen");
    // Settings > Theme: the themes this build has, the one in use marked.
    s.press({Key::circle});
    s.wait(0.6f);
    s.walk_settings(10, 11);
    s.wait(0.6f);
    s.shoot("T0-settings-theme");
    s.press({Key::cross});
    s.wait(0.8f);
    s.shoot("T1-theme");
    s.press({Key::cross, Key::circle});
    if (s.services.preferences().theme != pe::ui::th().id)
    {
        std::fprintf(stderr, "error: the theme chosen did not reach the settings\n");
        s.ok = false;
    }

    s.services.room = {Eden::Multiplayer::Phase::Connected, "", "Friends' room", {"PlayerPS5"}};
    s.restart();
    s.wait(1.0f);
    s.shoot("C4-home-room-connected");
    s.services.room = {};
    s.wait(0.5f);
    s.shoot("C5-home-room-disconnected");
    s.multiplayer();
    s.wait(1.0f);
    s.shoot("C6-multiplayer-off");

    // Two profiles: the home screen names who is playing.
    s.services.add_profile();
    s.restart();
    s.wait(2.0f);
    s.shoot("64-home-two-profiles");
    s.services.people.resize(1);

    // About: the community (its QR code, the server's name and address) beside the setup.
    s.restart();
    s.wait(1.0f);
    s.press({Key::l1}); // the last section
    s.wait(1.0f);
    s.shoot("23-about");

    // The card naming the community: once, at a start of the app, over the home screen when the
    // menu has arrived. Any button closes it for good: closed, it is saved, and the next start
    // opens without it.
    {
        pe::ui::Preferences fresh = s.services.preferences();
        fresh.community_seen = false;
        s.services.set_preferences(fresh);
        s.restart(true);
        s.wait(3.6f);
        s.shoot("23b-community-card");
        if (!s.launcher->community_open())
        {
            std::fprintf(stderr, "error: the community's card did not open at the first start\n");
            s.ok = false;
        }
        s.press({Key::circle});
        s.wait(0.6f);
        s.shoot("23c-community-card-closed");
        if (s.launcher->community_open() || !s.services.preferences().community_seen)
        {
            std::fprintf(stderr, "error: closing the community's card did not save it as seen\n");
            s.ok = false;
        }
        s.restart(true);
        s.wait(3.6f);
        if (s.launcher->community_open())
        {
            std::fprintf(stderr, "error: the community's card showed again after it was closed\n");
            s.ok = false;
        }
    }

    // What the home screen says when something is wrong, and before any game was played.
    s.services.setup_ready = false;
    s.restart();
    s.wait(2.0f);
    s.shoot("24-home-setup-required");
    s.services.setup_ready = true;
    s.services.launch_error = "The game's keys are missing from prod.keys.";
    s.restart();
    s.wait(2.0f);
    s.shoot("25-home-launch-failed");
    // Options offers the game that stopped its safe start: Quick settings on that row, and Cross
    // starts it once in safe mode (Safe Launch), armed for that game alone.
    s.press({Key::options});
    s.wait(0.8f);
    s.shoot("25c-home-safe-offer");
    {
        std::uint64_t title = 0;
        for (const pe::ui::Game &game : s.services.games())
            if (game.file == s.services.home().last_file)
                title = game.title_id;
        s.services.safe_armed = 0;
        s.press({Key::cross});
        s.wait(0.30f);
        s.shoot("25d-safe-starting");
        if (title == 0 || s.services.safe_armed != title)
        {
            std::fprintf(stderr, "error: the safe start was not armed for the game that stopped\n");
            s.ok = false;
        }
        s.wait(0.30f);
        s.shoot("25e-safe-starting-case");
    }
    s.services.launch_error.clear();
    s.services.crash_report = "/data/prosperoeden/logs/crash-20261001-213000.txt";
    s.restart();
    s.wait(2.0f);
    s.shoot("25b-home-crash-report");
    s.services.crash_report.clear();
    s.services.has_history = false;
    s.restart();
    s.wait(2.0f);
    s.shoot("26-home-first-run");
    s.services.has_history = true;

    // Controllers: one, then a third one joining (caught mid-bounce), then all four.
    s.services.connected_controllers = 0b0001;
    s.restart();
    s.wait(2.0f);
    s.shoot("27-home-one-controller");
    s.services.connected_controllers = 0b0101;
    s.wait(0.2f);
    s.shoot("28-home-controller-joining");
    s.services.connected_controllers = 0b1111;
    s.wait(2.0f);
    s.shoot("29-home-four-controllers");
    s.services.connected_controllers = 0b0011;

    // Games on download sources: listed beside the console's own, on their sources until downloaded.
    s.services.has_server = true;
    s.restart();
    s.wait(1.0f);
    s.library();
    s.wait(1.2f);
    s.walk(0, 5); // Lighthouse Keeper
    s.wait(0.6f);
    s.shoot("80-library-server-game");
    // Square: into the download queue; it starts at once.
    s.press({Key::square});
    s.wait(0.5f);
    s.shoot("81-library-queued");
    s.wait(2.0f);
    s.shoot("82-library-downloading");
    // Cross on another: played once it is downloaded, after the one downloading.
    s.walk(5, 8); // Orbit Postman
    s.wait(0.4f);
    s.press({Key::cross});
    s.wait(0.6f);
    s.shoot("83-download-waiting");
    // Its turn: it goes on from where it was, what it had read first for the check of its contents.
    for (int frame = 0; frame < 1200; ++frame)
    {
        bool checking = false;
        for (const pe::ui::Download &download : s.services.downloads_now())
            checking = checking || download.state == pe::ui::DownloadState::verifying;
        if (checking)
            break;
        s.frame();
    }
    s.wait(0.3f);
    s.shoot("83b-download-checking");
    s.wait(4.0f);
    s.shoot("84-download-running");
    // Done: the dialog closes and the game starts.
    for (int frame = 0; frame < 900 && s.launcher->selected_game().empty(); ++frame)
        s.frame();
    s.wait(0.3f);
    s.shoot("85-download-done-starting");
    {
        bool joined = false;
        for (const pe::ui::Game &game : s.services.games())
            joined = joined || (game.name == "Orbit Postman" && !game.remote);
        if (!joined || s.launcher->selected_game().empty())
        {
            std::fprintf(stderr, "error: a downloaded game did not join the library and start\n");
            s.ok = false;
        }
    }
    // A downloaded game from the server is deleted from the console in its settings, asked first.
    s.restart();
    s.wait(1.0f);
    s.library();
    s.wait(1.2f);
    s.walk(0, 8); // Orbit Postman
    s.wait(0.6f);
    s.shoot("94-library-downloaded");
    s.press({Key::triangle});
    s.wait(0.6f);
    s.press({Key::down, Key::down, Key::down, Key::down, Key::down, Key::down, Key::down, Key::down,
             Key::down, Key::down});
    s.wait(0.6f);
    s.shoot("95-game-delete-row");
    s.press({Key::cross});
    s.wait(0.4f);
    s.shoot("96-game-delete-asked");
    s.press({Key::cross});
    s.wait(1.0f);
    s.shoot("97-library-deleted");
    {
        bool remote = false;
        for (const pe::ui::Game &game : s.services.games())
            remote = remote || (game.name == "Orbit Postman" && game.remote);
        if (!remote)
        {
            std::fprintf(stderr, "error: a deleted game is not on the server only again\n");
            s.ok = false;
        }
    }
    // A download that stops part way: try again, cancel or close.
    s.services.download_fails = true;
    s.restart();
    s.wait(1.0f);
    s.library();
    s.wait(1.2f);
    s.walk(0, 11); // Rune Gardens
    s.wait(0.4f);
    // Two sources have it: which one, first.
    s.press({Key::cross});
    s.wait(0.6f);
    s.shoot("98-choose-source");
    s.press({Key::cross});
    s.wait(5.0f);
    s.shoot("86-download-failed");
    s.press({Key::circle});
    s.wait(0.6f);
    s.shoot("87-library-download-failed");
    // Settings > Downloads: the sources and the queue.
    s.press({Key::circle});
    s.wait(0.8f);
    s.settings();
    s.wait(1.0f);
    s.walk(0, 8);
    s.wait(0.6f);
    s.shoot("88-settings-downloads");
    s.press({Key::cross});
    s.wait(0.8f);
    s.shoot("89-downloads");
    s.press({Key::down});
    s.wait(0.6f);
    s.shoot("90-downloads-failed-row");
    s.press({Key::square});
    s.wait(0.6f);
    s.shoot("91-downloads-cancelled");
    s.services.download_fails = false;
    // The server cannot be reached, and no server at all.
    s.services.server_fails = true;
    s.press({Key::circle});
    s.wait(0.6f);
    s.press({Key::cross});
    s.wait(0.8f);
    s.shoot("92-downloads-source-offline");
    s.services.server_fails = false;
    s.services.has_server = false;
    s.restart();
    s.wait(1.0f);
    s.settings();
    s.wait(1.0f);
    s.walk(0, 8);
    s.press({Key::cross});
    s.wait(0.8f);
    s.shoot("93-downloads-not-set-up");

    // Save sync: before a game starts its save data is put in step with the server's.
    s.services.save_sync_on = true;
    s.restart();
    s.wait(1.0f);
    s.library();
    s.wait(1.2f);
    s.press({Key::cross});
    s.wait(0.6f);
    s.shoot("A0-save-sync-working");
    // Both changed: the player chooses.
    s.services.save_sync_conflict = true;
    s.wait(2.0f);
    s.shoot("A1-save-sync-conflict");
    s.press({Key::down});
    s.wait(0.4f);
    s.shoot("A2-save-sync-conflict-server");
    s.press({Key::cross});
    for (int frame = 0; frame < 600 && s.launcher->selected_game().empty(); ++frame)
        s.frame();
    if (s.launcher->selected_game().empty())
    {
        std::fprintf(stderr, "error: the game did not start after its save data was synced\n");
        s.ok = false;
    }
    // The server cannot be reached: play anyway, try again, or not.
    s.services.save_sync_fails = true;
    s.restart();
    s.wait(1.0f);
    s.library();
    s.wait(1.2f);
    s.press({Key::cross});
    s.wait(3.0f);
    s.shoot("A3-save-sync-failed");
    s.press({Key::down, Key::down, Key::cross});
    s.wait(0.8f);
    s.services.save_sync_fails = false;
    // After a game, once the menu is back: its save data goes up, with a notice.
    s.services.played("Starfall Odyssey");
    s.restart(false);
    s.wait(2.4f);
    s.shoot("A4-save-sync-backed-up");
    // A server too old for the save sync: before a game, play anyway or not; after one, confirmed.
    s.services.save_sync_too_old = true;
    s.restart();
    s.wait(1.0f);
    s.library();
    s.wait(1.2f);
    s.press({Key::cross});
    s.wait(3.0f);
    s.shoot("A5-save-sync-too-old");
    s.press({Key::circle});
    s.wait(0.8f);
    s.services.played("Starfall Odyssey");
    s.restart(false);
    s.wait(3.0f);
    s.shoot("A6-save-sync-too-old-after");
    s.press({Key::cross});
    s.wait(0.8f);
    s.shoot("A7-save-sync-too-old-confirmed");
    s.services.save_sync_too_old = false;
    s.services.save_sync_on = false;

    // Settings > Save sync: the profiles and their servers; pairing one by a QR code.
    s.restart();
    s.wait(1.0f);
    s.settings();
    s.wait(1.0f);
    s.walk(0, 9);
    s.wait(0.6f);
    s.shoot("B0-settings-save-sync");
    s.press({Key::cross});
    s.wait(0.8f);
    s.shoot("B1-save-sync-profiles");
    s.press({Key::cross});
    s.wait(0.6f);
    s.shoot("B2-save-sync-choose-server");
    s.press({Key::cross});
    s.wait(1.5f);
    s.shoot("B3-pairing-code");
    s.wait(10.0f);
    s.shoot("B4-pairing-done");
    s.press({Key::cross});
    s.wait(0.8f);
    s.shoot("B5-save-sync-paired");
    s.press({Key::down, Key::square});
    s.wait(0.4f);
    s.shoot("B6-save-sync-unlink-asked");

    // Settings > Apps, the last tile or row: the apps, a new one installed, an update that fails,
    // opening one with no payload loader, then opening one (Nightshade closes).
    s.restart();
    s.wait(1.0f);
    s.settings();
    s.wait(1.0f);
    s.walk_settings(0, 13);
    s.wait(0.6f);
    s.shoot("N0-settings-apps");
    s.press({Key::cross});
    s.wait(0.8f);
    s.shoot("N1-apps");
    if (s.services.apps_refreshed != 1)
    {
        std::fprintf(stderr, "error: the Apps dialog did not ask for the releases\n");
        s.ok = false;
    }
    s.press({Key::down, Key::down});
    s.wait(0.5f);
    s.shoot("N2-apps-not-installed");
    s.press({Key::cross});
    s.wait(5.0f);
    s.shoot("N3-apps-downloading");
    for (int frame = 0; frame < 1200 && s.services.app_steps >= 0; ++frame)
        s.frame();
    s.wait(0.5f);
    s.shoot("N4-apps-installed");
    if (s.services.app_list[2].installed != "01.005.009")
    {
        std::fprintf(stderr, "error: the app installed did not reach the list\n");
        s.ok = false;
    }
    // Datura: the original project's newer release, Square; it fails.
    s.press({Key::up});
    s.wait(0.5f);
    s.shoot("N5-apps-update");
    s.services.app_fails = true;
    s.press({Key::square});
    for (int frame = 0; frame < 1200 && s.services.app_steps >= 0; ++frame)
        s.frame();
    s.wait(0.5f);
    s.shoot("N6-apps-update-failed");
    s.services.app_fails = false;
    // Open, with no payload loader: the card says so (Left closes it and does nothing else).
    s.press({Key::left});
    s.services.app_open = pe::ui::AppOpen::no_loader;
    s.press({Key::cross});
    s.wait(0.6f);
    s.shoot("N7-apps-no-loader");
    s.press({Key::left});
    s.services.app_open = pe::ui::AppOpen::closing;
    s.press({Key::cross});
    s.wait(0.4f);
    s.shoot("N8-apps-opening");
    s.wait(2.0f);
    if (!s.launcher->done())
    {
        std::fprintf(stderr, "error: opening an app did not close the launcher\n");
        s.ok = false;
    }
}

// Nightshade's own layout (PE_THEME=nightly, Theme::showcase): its screens, and checks that its
// walk does what it says. The walk of every other screen (pictures) follows Canopy's layout.
void showcase_pictures(Stage &s)
{
    const auto expect = [&](bool good, const char *what)
    {
        if (!good)
        {
            std::fprintf(stderr, "error: %s\n", what);
            s.ok = false;
        }
    };
    s.restart(true);
    s.frame();
    s.shoot("S00a-opening");
    s.wait(0.9f);
    s.shoot("S00b-opening-mark");
    s.wait(0.9f);
    s.shoot("S00c-opening-to-bar");
    // Home: the games are read on a thread of their own; then the focus is on the first cover.
    for (int tries = 0; tries < 600 && !s.launcher->home_shelf_focused(); ++tries)
    {
        s.frame();
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    s.wait(2.0f);
    expect(s.launcher->home_shelf_focused(), "the home screen's focus did not start on its row of covers");
    s.shoot("S01-home");
    s.press({Key::right});
    s.wait(0.25f);
    s.shoot("S02a-home-art-changing");
    s.wait(0.8f);
    s.shoot("S02-home-second");
    s.press({Key::up});
    s.wait(0.6f);
    expect(!s.launcher->home_shelf_focused(), "Up from the row of covers did not reach Play");
    s.shoot("S03-home-play");
    s.press({Key::right});
    s.wait(0.5f);
    s.shoot("S04-home-game-settings-button");
    // The game's settings from the home screen, and back.
    s.press({Key::triangle});
    s.wait(0.9f);
    s.shoot("S05-game-settings");
    s.press({Key::right});
    s.wait(0.6f);
    s.shoot("S05b-game-settings-handheld");
    s.press({Key::down, Key::cross});
    s.wait(0.6f);
    s.shoot("S05c-game-video");
    s.press({Key::circle});
    s.wait(0.4f);
    s.press({Key::circle});
    s.wait(0.9f);
    expect(s.launcher->section_shown() == 0, "the game's settings did not go back to the home screen");
    s.shoot("S06-home-after-game-settings");
    // Quick settings over the home screen.
    s.press({Key::down, Key::options});
    s.wait(0.8f);
    s.shoot("S07-home-quick-settings");
    s.press({Key::circle});
    s.wait(0.6f);

    // The Library: R1, the grid, along it and down it.
    s.press({Key::r1});
    s.wait(1.4f);
    // (The preview draws only for a picture: one frame drawn asks for the grid's covers, which are
    // then read a few a frame, as on the console where every frame is drawn.)
    s.render();
    s.wait(0.4f);
    expect(s.launcher->section_shown() == 1, "R1 from the home screen did not open the Library");
    s.shoot("S10-library");
    s.press({Key::right, Key::right, Key::down});
    s.wait(0.8f);
    s.shoot("S11-library-moved");
    s.press({Key::down, Key::down});
    s.wait(0.8f);
    s.shoot("S12-library-scrolled");
    // A favorite, from Quick settings: its row after the overlay's.
    s.press({Key::options});
    s.wait(0.8f);
    s.shoot("S13-library-quick");
    s.press({Key::down, Key::down, Key::down, Key::down, Key::down, Key::down, Key::down});
    s.wait(0.5f);
    s.shoot("S14-quick-favorite");
    s.press({Key::cross});
    s.wait(0.4f);
    expect(s.services.favorite_files.size() == 1, "Quick settings' Favorite did not mark the game");
    s.shoot("S14b-quick-favorite-on");
    const int cover_steps = s.services.frame_gen_state() == 0 && s.services.mihawkgen_state() == 0 ? 1 : 2;
    for (int i = 0; i < cover_steps; ++i) s.press({Key::down});
    s.press({Key::cross});
    expect(s.launcher->cover_art_open(), "Switch Quick settings did not open cover art");
    s.wait(.5f); s.render(); s.wait(.2f);
    s.shoot("C00-switch-cover-art");
    s.press({Key::circle});
    s.press({Key::circle});
    s.wait(0.6f);
    // The filters: up from the grid's first row, along to Favorites.
    for (int up = 0; up < 8; ++up)
        s.press({Key::up});
    s.wait(0.5f);
    s.shoot("S15-library-filters");
    s.press({Key::right, Key::right, Key::cross});
    s.wait(0.8f);
    expect(s.launcher->library_shown() == 1, "the Favorites filter did not leave the one favorite");
    s.shoot("S16-library-favorites");
    s.press({Key::left, Key::cross});
    s.wait(0.8f);
    s.shoot("S17-library-recent");
    s.press({Key::left, Key::cross});
    s.wait(0.4f);
    // The search: the keyboard's answer (on a thread of its own) filters the games.
    s.press({Key::left});
    s.services.typed_search = "sample software 1";
    s.press({Key::cross});
    for (int tries = 0; tries < 400 && s.launcher->library_shown() > 12; ++tries)
    {
        s.frame();
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    s.wait(0.8f);
    expect(s.launcher->library_shown() > 0 && s.launcher->library_shown() <= 12,
           "the search did not leave the games it names");
    s.shoot("S18-library-search");
    // Circle clears the search.
    s.press({Key::circle});
    s.wait(0.6f);
    s.shoot("S19-library-search-cleared");

    // Settings: R1 twice (Multiplayer between); the column and the focused category's panel.
    s.press({Key::down});
    s.press({Key::r1});
    s.wait(1.2f);
    expect(s.launcher->section_shown() == 2, "R1 from the Library did not open Multiplayer");
    s.shoot("S30-multiplayer");
    s.press({Key::r1});
    s.wait(1.2f);
    expect(s.launcher->section_shown() == 3, "R1 from Multiplayer did not open Settings");
    s.shoot("S20-settings");
    s.press({Key::down});
    s.wait(0.8f);
    s.shoot("S21-settings-video");
    s.press({Key::cross});
    s.wait(0.8f);
    s.shoot("S22-settings-video-open");
    s.press({Key::circle});
    s.wait(0.6f);
    s.press({Key::down});
    s.wait(0.6f);
    s.shoot("S23-settings-performance");
    s.press({Key::down, Key::down, Key::down});
    s.wait(0.6f);
    s.shoot("S24-settings-accessibility");
    s.press({Key::cross});
    s.wait(0.8f);
    s.shoot("S25-settings-accessibility-open");
    s.press({Key::circle});
    s.wait(0.6f);
    // Profiles, Game files and Language from the column (Accessibility is its sixth row).
    s.press({Key::up, Key::up, Key::up, Key::up, Key::up, Key::cross});
    s.wait(0.8f);
    s.shoot("S25b-settings-profiles");
    s.press({Key::circle});
    s.wait(0.6f);
    s.press({Key::down, Key::down, Key::down, Key::down, Key::down, Key::down, Key::down, Key::cross});
    s.wait(1.0f);
    s.shoot("S25c-game-files");
    s.press({Key::options, Key::cross});
    expect(s.launcher->managing_game_folders(), "Game files did not open the system folder manager");
    s.shoot("F00-game-folders-from-settings");
    s.press({Key::circle, Key::circle, Key::circle});
    s.wait(0.8f);
    s.press({Key::down, Key::down, Key::down, Key::cross});
    s.wait(1.0f);
    s.shoot("S25d-language");
    s.press({Key::circle});
    s.wait(0.8f);
    s.press({Key::down, Key::down, Key::down, Key::cross});
    s.wait(1.0f);
    s.shoot("S25e-apps");
    s.press({Key::circle});
    s.wait(0.6f);
    for (int down = 0; down < 12; ++down)
        s.press({Key::down});
    s.wait(0.8f);
    s.shoot("S26-settings-about-row");
    s.press({Key::cross});
    s.wait(1.0f);
    s.shoot("S27-about");
    expect(s.launcher->section_shown() == 3, "About is not a page of Settings");
    s.press({Key::circle});
    s.wait(0.8f);
    s.press({Key::l1, Key::l1, Key::l1});
    s.wait(1.2f);
    expect(s.launcher->section_shown() == 0, "L1 from Settings did not come back home");
    s.shoot("S28-home-again");

    // Far along the home row: the focus and the row move with it.
    s.press({Key::down});
    for (int right = 0; right < 9; ++right)
        s.press({Key::right});
    s.wait(1.0f);
    expect(s.launcher->shelf_focus() >= 9 && s.launcher->shelf_scrolled() > 100.0f,
           "the home row's focus or scroll did not follow Right");
    s.shoot("S29-home-row-scrolled");
    // A game the Library's filter leaves out (Recently played) has its settings saved for itself:
    // its page opens over the home screen, for the game shown.
    {
        const std::uint64_t shown = s.launcher->shown_title();
        s.press({Key::r1});
        s.wait(1.0f);
        for (int up = 0; up < 6; ++up)
            s.press({Key::up});
        s.press({Key::right, Key::cross});
        s.wait(0.6f);
        s.press({Key::l1});
        s.wait(1.0f);
        expect(s.launcher->shown_title() == shown, "the home screen did not show its row's game again");
        s.press({Key::triangle});
        s.wait(0.9f);
        // (Let a reading of the games land while the page is open.)
        for (int tries = 0; tries < 100; ++tries)
        {
            s.frame();
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        s.press({Key::down, Key::cross, Key::right});
        s.wait(0.6f);
        expect(s.services.saved_title == shown, "a game's settings were saved for another game");
        s.shoot("S29b-home-page-saved");
        s.press({Key::left, Key::circle});
        s.wait(0.4f);
        s.press({Key::circle});
        s.wait(0.9f);
        expect(s.launcher->section_shown() == 0 && s.launcher->shown_title() == shown,
               "the game's page did not come back to the home screen's game");
    }

    // What the home screen says when something is wrong.
    s.services.setup_ready = false;
    s.restart();
    s.wait(2.0f);
    s.shoot("S40-home-setup-required");
    s.services.setup_ready = true;
    s.services.launch_error = "The game's keys are missing from prod.keys.";
    s.restart();
    s.wait(2.0f);
    s.shoot("S41-home-launch-failed");
    s.services.launch_error.clear();
}

// The first seconds after the app is started, one frame per call of frame().
void check_vita_catalog(Stage& stage) {
    using namespace Nightshade::Systems;
    using namespace Nightshade::Systems::Test;
    auto& services = stage.services;
    const auto expect = [&](bool result, const char* reason) {
        if (!result) {
            std::fprintf(stderr, "error: PS Vita catalog: %s\n", reason);
            stage.ok = false;
        }
        return result;
    };
    const auto folder = std::filesystem::canonical(stage.output);
    const auto file = folder / "Paper Comet.vpk";
    {
        std::ofstream fixture(file, std::ios::binary);
        fixture << VitaZip({{"eboot.bin", kVitaBoot}, {"sce_sys/param.sfo", SampleVitaSfo()}});
        if (!expect(fixture.good(), "could not write the original VPK fixture")) return;
    }
    const auto scan = Scan({{System::psvita, "fixture", folder.string()}});
    if (!expect(scan.issues.empty() && scan.games.size() == 1 && scan.games.front().name == "Paper Comet II",
                "the VPK did not enter the real catalog")) return;
    const auto& title = scan.games.front();
    pe::ui::Game game;
    game.file = title.key; game.name = title.name; game.system = title.system;
    game.launch_problem = "PS Vita engine is not included in this development build yet.";
    services.extra_games = {game};
    services.has_server = false;
    if (!expect(!services.system_setup(System::psvita).engine_available, "setup made Vita playable")) return;

    stage.restart();
    stage.wait(2.0f);
    stage.press({Key::r1});
    for (int i = 0; i < 400 && stage.launcher->library_shown() == 0; ++i) {
        stage.frame();
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    for (int i = 0; i < 20; ++i) stage.press({Key::up});
    stage.press({Key::right, Key::right, Key::right, Key::cross});
    stage.wait(0.8f);
    stage.walk(0, static_cast<int>(kSystems.size()), 3);
    stage.wait(0.8f);
    stage.shoot("vita-picker");
    stage.press({Key::square});
    stage.wait(0.8f);
    stage.shoot("vita-setup-unavailable");
    stage.press({Key::circle, Key::cross});
    stage.wait(0.8f);
    if (!expect(stage.launcher->library_shown() == 1, "the Vita filter did not isolate its package")) return;
    stage.press({Key::cross});
    stage.wait(0.8f);
    stage.shoot("vita-library-unavailable");
    if (expect(stage.launcher->selected_game().empty(), "a planned Vita title committed a launch"))
        std::puts("PASS: actual VPK scanner, rendered PS Vita picker and setup, Vita-only filter and refused launch");
}

void check_launcher_motion(Stage& stage) {
    using pe::tween::PresentationClock;
    using pe::tween::Spring;
    const auto expect = [&](bool correct, const char* failure) {
        if (!correct) { std::fprintf(stderr, "error: launcher motion: %s\n", failure); stage.ok = false; }
        return correct;
    };
    const auto position = [](int rate, float damping) {
        PresentationClock clock(rate);
        Spring spring;
        spring.target = 1.0f;
        for (int i = 0; i < rate / 5; ++i) spring.update(clock.step(1.0f / rate), 20.0f, damping);
        return spring.value;
    };
    for (const float damping : {0.84f, 1.0f}) {
        if (!expect(std::abs(position(60, damping) - position(120, damping)) < 0.0001f,
                    "the same spring elapsed time differs across refresh rates")) return;
    }
    if (!expect(position(60, 0.84f) > position(60, 1.0f), "focus and scrolling have the same response")) return;
    PresentationClock clock(60);
    constexpr float period = 1.0f / 60.0f;
    float total = 0.0f;
    float largest = 0.0f;
    float smallest = 1.0f;
    for (int i = 0; i < 120; ++i) {
        const float step = clock.step(period + (i % 2 == 0 ? 0.002f : -0.002f));
        total += step;
        largest = std::max(largest, step);
        smallest = std::min(smallest, step);
    }
    if (!expect(largest - smallest < 0.002f && std::abs(total - 2.0f) < 0.002f,
                "jitter was not reduced or changed elapsed time")) return;
    if (!expect(std::abs(clock.step(period * 2.0f) - period * 2.0f) < 0.001f && clock.step(0.2f) == 0.05f,
                "missed refresh or long stall was handled as a single refresh")) return;
    clock.reset(60);
    double measured = 0.0;
    double motion_time = 0.0;
    for (int i = 0; i < 120; ++i) {
        const float elapsed = i % 2 == 0 ? 0.0185f : 0.0125f;
        measured += elapsed;
        motion_time += clock.step(elapsed);
    }
    if (!expect(std::abs(motion_time - measured) < 0.0001, "mixed jitter changed elapsed animation time")) return;
    clock.step(period + 0.002f);
    clock.reset(120);
    if (!expect(clock.step(1.0f / 120.0f) == 1.0f / 120.0f, "display reset reused the previous timing correction")) return;
    clock.reset(0);
    if (!expect(clock.step(0.013f) == 0.013f && clock.step(-0.1f) == 0.0f,
                "unknown refresh should use measured time")) return;

    const bool reduced = stage.services.preferences().reduce_motion;
    pe::ui::look().reduce_motion = false;
    pe::ui::ListView list;
    list.visible = 3;
    list.reset(9, 0);
    list.select(7);
    list.update(period);
    if (!expect(list.scroll() > 0 && list.scroll() < 5 * list.pitch && list.cursor() < 7 * list.pitch,
                "ordinary selection did not animate a scroll")) return;
    pe::ui::look().reduce_motion = true;
    list.update(period);
    const bool snapped = list.scroll() == 5 * list.pitch && list.cursor() == 7 * list.pitch;
    pe::ui::look().reduce_motion = reduced;
    if (!expect(snapped, "Reduce motion did not move the scroll and the selection immediately")) return;

    {
        pe::ui::RuntimeLauncher runtime(stage.services, stage.textures, stage.fonts, stage.batch, false,
                                        stage.output + "/motion-runtime");
        for (const auto key : {Key::r1, Key::r1, Key::r1, Key::down, Key::down, Key::down, Key::down, Key::down,
                               Key::cross, Key::down, Key::down}) {
            runtime.press(key);
            runtime.update(period, period);
        }
        // This frame is inside the runtime's 250 ms preference polling interval.
        runtime.press(Key::cross);
        runtime.update(period, period);
        if (!expect(stage.services.preferences().reduce_motion != reduced && pe::ui::look().reduce_motion != reduced,
                    "Reduce Motion did not take effect before the next runtime preference poll")) return;
        runtime.press(Key::cross);
        runtime.update(period, period);
        if (!expect(stage.services.preferences().reduce_motion == reduced && pe::ui::look().reduce_motion == reduced,
                    "restoring Reduce Motion did not take effect before the next runtime preference poll")) return;
    }
    stage.restart();
    stage.wait(1.5f);
    stage.press({Key::r1, Key::r1, Key::r1});
    clock.reset(120);
    for (int i = 0; i < 24; ++i) {
        const float elapsed = 1.0f / 120.0f + (i % 2 == 0 ? 0.001f : -0.001f);
        stage.launcher->update(elapsed, clock.step(elapsed));
    }
    stage.shoot(reduced ? "motion-reduced" : "motion-120hz");
    if (expect(stage.launcher->section_shown() == 3, "settings navigation changed with the animation clock"))
        std::puts("PASS: display timing, distinct spring response, immediate reduced-motion geometry, and rendered launcher navigation");
}

void check_graphics_recovery(Stage& stage) {
    using Eden::GraphicsRecovery::Mode;
    auto& services = stage.services;
    const auto games = services.games();
    const auto previous = services.home().last_file;
    const auto game = std::find_if(games.begin(), games.end(), [&](const pe::ui::Game& item) {
        return item.system == Nightshade::Systems::System::switch1 && !item.remote &&
               item.title_id != 0 && item.file != previous;
    });
    const auto expect = [&](bool correct, const char* failure) {
        if (!correct) { std::fprintf(stderr, "error: graphics recovery: %s\n", failure); stage.ok = false; }
        return correct;
    };
    if (!expect(game != games.end(), "no distinct recovery game")) return;
    services.launch_error = "Graphics backend initialization failed.";
    for (const auto mode : {Mode::use_opengl, Mode::lower_resolution}) {
        services.graphics_retry = {game->file, game->title_id, mode, true};
        services.arm_safe_launch(0, {});
        stage.restart();
        stage.wait(2.0f);
        const auto scan_deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (stage.launcher->library_scanning() && std::chrono::steady_clock::now() < scan_deadline) {
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
            stage.frame();
        }
        if (!expect(!stage.launcher->library_scanning() && stage.launcher->library_shown() > 0,
                    "the Library scan did not load the recovery fixture")) return;
        const auto heard_before = stage.heard.size();
        stage.press({Key::options});
        stage.wait(0.8f);
        if (!expect(std::find(stage.heard.begin() + heard_before, stage.heard.end(), pe::audio::Cue::modal_open) !=
                        stage.heard.end(), "Options did not open the recovery confirmation")) return;
        if (!expect(stage.launcher->selected_game().empty() && services.safe_armed == 0,
                    "offering recovery launched a game")) return;
        stage.shoot(mode == Mode::use_opengl ? "recovery-renderer" : "recovery-memory");
        stage.press({Key::cross});
        stage.wait(0.6f);
        if (!expect(stage.launcher->selected_game() == services.game_path(game->file) &&
                    services.safe_armed == game->title_id && services.recovery_armed == mode,
                    "confirming recovery used the wrong game or settings")) return;
    }
    services.graphics_retry = {{}, 0, Mode::none, true};
    if (!expect(services.home().safe_launch_file.empty(), "an ineligible graphics error offered another game")) return;
    services.graphics_retry = {game->file, game->title_id, Mode::use_opengl, true};
    services.removed.push_back(game->file);
    if (expect(services.home().safe_launch_file.empty(), "a removed game left an offer for another title"))
        std::puts("PASS: the launcher offers the correct failed game, waits for confirmation, and selects the requested safe settings");
}

void check_controller_mapping(Stage &stage)
{
    stage.restart();
    stage.wait(1.5f);
    if (pe::ui::th().showcase)
        stage.press({Key::r1, Key::r1, Key::r1});
    else
        stage.settings();
    stage.wait(0.8f);
    stage.walk_settings(0, 4);
    stage.press({Key::cross, Key::down, Key::down, Key::cross});
    stage.wait(1.0f);
    stage.shoot("mapping-default");

    const auto viewport = pe::gfx::fit_viewport(stage.width, stage.height);
    const auto focus = stage.services.preferences().high_contrast ? pe::ui::th().title : pe::ui::th().accent_pale;
    const auto ring_pixels = [&](float x, float y) {
        int matching = 0;
        const int x0 = static_cast<int>(viewport.offset_x + (x - 20.0f) * viewport.scale);
        const int x1 = static_cast<int>(viewport.offset_x + (x + 20.0f) * viewport.scale);
        const int y0 = stage.height - 1 - static_cast<int>(viewport.offset_y + (y + 20.0f) * viewport.scale);
        const int y1 = stage.height - 1 - static_cast<int>(viewport.offset_y + (y - 20.0f) * viewport.scale);
        for (int py = y0; py <= y1; ++py)
        {
            for (int px = x0; px <= x1; ++px)
            {
                const float local_x = (px + 0.5f - viewport.offset_x) / viewport.scale - x;
                const float local_y = (stage.height - py - 0.5f - viewport.offset_y) / viewport.scale - y;
                const float radius_sq = local_x * local_x + local_y * local_y;
                if (radius_sq < 17.0f * 17.0f || radius_sq > 21.0f * 21.0f)
                    continue;
                const auto at = (static_cast<std::size_t>(py) * stage.width + px) * 4;
                const float delta = std::abs(stage.pixels[at] - 255.0f * focus.r) +
                                    std::abs(stage.pixels[at + 1] - 255.0f * focus.g) +
                                    std::abs(stage.pixels[at + 2] - 255.0f * focus.b);
                if (delta < 30.0f)
                    ++matching;
            }
        }
        return matching;
    };
    const int circle_before = ring_pixels(1502.0f, 553.0f);
    const int square_before = ring_pixels(1448.0f, 553.0f);
    stage.press({Key::right});
    stage.wait(0.8f);
    stage.shoot("mapping-reassigned");
    const auto moved = stage.services.preferences().mapping;
    const int circle_after = ring_pixels(1502.0f, 553.0f);
    const int square_after = ring_pixels(1448.0f, 553.0f);
    stage.press({Key::square});
    stage.wait(0.6f);
    stage.shoot("mapping-restored");
    if (moved[0] != 2 || moved[3] != 1 || circle_before < circle_after + 20 || square_after < square_before + 20 ||
        stage.services.preferences().mapping != pe::ui::kDefaultMapping)
    {
        std::fprintf(stderr, "error: controller assignment and ring did not follow remap (Circle %d to %d, Square %d to %d)\n",
                     circle_before, circle_after, square_before, square_after);
        stage.ok = false;
        return;
    }

    stage.restart();
    for (int tries = 0; tries < 400 && stage.launcher->library_shown() == 0; ++tries)
    {
        stage.frame();
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    stage.wait(1.0f);
    stage.press({Key::triangle, Key::down, Key::down, Key::down, Key::down, Key::cross,
                 Key::down, Key::right, Key::cross, Key::right});
    stage.wait(0.8f);
    stage.shoot("mapping-game");
    const auto game = stage.services.game_settings(stage.services.saved_title);
    if (!game.own_mapping || game.mapping[0] != 2 || game.mapping[3] != 1 ||
        ring_pixels(1448.0f, 553.0f) < square_before + 20 ||
        stage.services.preferences().mapping != pe::ui::kDefaultMapping)
    {
        std::fprintf(stderr, "error: per-game controller focus or profile isolation failed\n");
        stage.ok = false;
        return;
    }
    std::printf("PASS: global and per-game mapping highlight the physical assignment (Circle %d to %d, Square %d to %d)\n",
                circle_before, circle_after, square_before, square_after);
}

void check_continue(Stage& stage) {
    auto& services = stage.services;
    services.has_server = false;
    const auto available = services.games();
    if (available.empty()) { stage.ok = false; return; }
    const auto switch_game = available.front();
    auto classic = switch_game;
    classic.name = "Original Orchard NES";
    classic.system = Nightshade::Systems::System::nes;
    classic.file = Nightshade::Systems::Key({classic.system, "fixture-usb", "Original Orchard.nes"});
    classic.title_id = 0;
    classic.cover.clear();
    services.extra_games = {classic};
    services.recent_activity_settings = stage.output + "/continue-settings.json";
    const auto& file = services.recent_activity_settings;
    const auto expect = [&](bool result, const char* reason) {
        if (!result) {
            std::fprintf(stderr, "error: Continue: %s\n", reason);
            stage.ok = false;
        }
        return result;
    };
    if (!expect(Eden::SaveRecentGame(switch_game.file, file) && Eden::SaveRecentGame(classic.file, file) &&
                Eden::RecordRecentActivity(switch_game.file, 3800, false, file) &&
                Eden::RecordRecentActivity(classic.file, 420, true, file), "fixture did not save")) return;
    const auto frame_cache = stage.output + "/recent-frames";
    constexpr auto player = "11111111111111111111111111111111";
    const std::array<std::uint8_t, 4> blue{26, 120, 244, 255};
    const auto image = Nightshade::RecentFrames::Encode(blue, 1, 1, 4.0 / 3.0);
    const std::array<std::uint8_t, 4> green{75, 232, 24, 255};
    const auto switch_image = Nightshade::RecentFrames::Encode(green, 1, 1, 16.0 / 9.0);
    const std::vector<std::string> recent{classic.file, switch_game.file};
    if (!expect(Nightshade::RecentFrames::Publish(frame_cache, player, classic.file, recent, image) &&
                Nightshade::RecentFrames::Publish(frame_cache, player, switch_game.file, recent, switch_image),
                "could not write the original gameplay thumbnail fixture")) return;
    services.recent_classic_frame = Nightshade::RecentFrames::Current(frame_cache, player, classic.file);
    services.recent_switch_frame = Nightshade::RecentFrames::Current(frame_cache, player, switch_game.file);
    services.recent_frame_resumable = true;
    const auto open = [&] {
        stage.restart();
        stage.wait(1.0f);
        stage.press({Key::l1});
        stage.wait(0.8f);
        return expect(stage.launcher->section_shown() == 5, "the Continue tab did not open");
    };
    if (!open()) return;
    const auto viewport = pe::gfx::fit_viewport(stage.width, stage.height);
    const int px = static_cast<int>(275.0f * viewport.scale + viewport.offset_x);
    const int py = stage.height - 1 - static_cast<int>(310.0f * viewport.scale + viewport.offset_y);
    const auto at = (static_cast<std::size_t>(py) * stage.width + px) * 4;
    const auto frame_visible = [&] { return stage.pixels[at] < 50 && stage.pixels[at + 2] > 210; };
    const int switch_x = static_cast<int>(722.0f * viewport.scale + viewport.offset_x);
    const auto switch_at = (static_cast<std::size_t>(py) * stage.width + switch_x) * 4;
    const auto switch_frame_visible = [&] { return stage.pixels[switch_at] < 110 && stage.pixels[switch_at + 1] > 200; };
    for (int i = 0; i < 180; ++i) {
        stage.frame();
        stage.render();
        if (frame_visible() && switch_frame_visible()) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    if (!expect(frame_visible(), "the classic card did not show its saved gameplay frame") ||
        !expect(switch_frame_visible(), "the Switch card did not show its saved gameplay frame")) return;
    stage.shoot("continue-wall");
    const auto resume_hint_ink = [&] {
        unsigned ink = 0;
        for (int y = 996; y < 1026; ++y) for (int x = 1020; x < 1330; ++x) {
            const int sx = static_cast<int>(x * viewport.scale + viewport.offset_x);
            const int sy = stage.height - 1 - static_cast<int>(y * viewport.scale + viewport.offset_y);
            const auto pixel = (static_cast<std::size_t>(sy) * stage.width + sx) * 4;
            if (stage.pixels[pixel] > 140 && stage.pixels[pixel + 1] > 150 && stage.pixels[pixel + 2] > 140) ++ink;
        }
        return ink;
    };
    const unsigned classic_ink = resume_hint_ink();
    stage.press({Key::right, Key::square});
    stage.wait(0.8f);
    stage.shoot("continue-switch-play");
    if (!expect(classic_ink > resume_hint_ink() + 200, "the extra Resume saved frame hint did not render") ||
        !expect(stage.launcher->selected_game().empty(), "Square launched a Switch game")) return;
    stage.press({Key::cross});
    stage.wait(1.0f);
    if (!expect(stage.launcher->selected_game() == services.game_path(switch_game.file) &&
                !stage.launcher->frame_resume_requested(), "selected Switch card did not use the ordinary launch path")) return;
    if (!open()) return;
    services.removed.push_back(classic.file);
    stage.wait(1.1f);
    stage.press({Key::cross});
    stage.wait(1.0f);
    if (!expect(stage.launcher->selected_game() == services.game_path(switch_game.file) &&
                Eden::LoadRecentGames(file).front() == classic.file,
                "an unplugged game's card did not disappear while keeping its history")) return;
    services.removed.clear();
    if (!open()) return;
    stage.press({Key::cross});
    stage.wait(1.0f);
    if (!expect(stage.launcher->selected_game() == classic.file && !stage.launcher->frame_resume_requested(),
                "Play on a classic card requested a frame resume")) return;
    if (!open()) return;
    stage.press({Key::square});
    stage.wait(1.0f);
    if (!expect(stage.launcher->selected_game() == classic.file && stage.launcher->frame_resume_requested(),
                "the explicit Resume saved frame action lost the original game key or intent")) return;
    services.launch_error = "The game, emulator, settings or save changed. Choose Play to use the current game save.";
    stage.restart();
    stage.wait(1.0f);
    stage.shoot("continue-frame-unavailable");
    if (!expect(services.home().launch_failed && stage.launcher->selected_game().empty(),
                "a refused frame should show launch failure without automatically starting a game")) return;
    if (!open()) return;
    stage.press({Key::cross});
    stage.wait(1.0f);
    if (!expect(stage.launcher->selected_game() == classic.file && !stage.launcher->frame_resume_requested(),
                "Play was unavailable after the frame was refused")) return;
    services.launch_error.clear();
    services.recent_frame_resumable = false;
    if (!open()) return;
    stage.press({Key::square});
    stage.wait(0.8f);
    if (!expect(stage.launcher->selected_game().empty(), "there was no saved frame to resume")) return;
    services.recent_frame_resumable = true;
    for (const auto key : {Key::cross, Key::square}) {
        pe::ui::RuntimeLauncher runtime(services, stage.textures, stage.fonts, stage.batch, false,
                                        stage.output + "/continue-runtime");
        for (int frame = 0; frame < 60; ++frame) runtime.update(1.0f / 60.0f);
        runtime.press(Key::l1);
        for (int frame = 0; frame < 48; ++frame) runtime.update(1.0f / 60.0f);
        runtime.press(key);
        for (int frame = 0; frame < 60; ++frame) runtime.update(1.0f / 60.0f);
        if (!expect(runtime.done() && runtime.selected_game() == classic.file &&
                        runtime.frame_resume_requested() == (key == Key::square),
                    "the native runtime launcher did not forward the built-in launch choice")) return;
    }
    std::puts("PASS: Continue renders Play and Resume, forwards native launch intent, offers Play after failure, and preserves Switch and disconnected history");
}

void check_collections(Stage& stage) {
    namespace fs = std::filesystem;
    using Nightshade::Collections::Result;
    using Nightshade::Systems::System;
    auto& services = stage.services;
    const auto expect = [&](bool success, const char* message) {
        if (!success) { std::fprintf(stderr, "error: collections: %s\n", message); stage.ok = false; }
        return success;
    };
    const auto wait_for = [&](const auto& condition) {
        for (int i = 0; i < 400 && !condition(); ++i) {
            stage.frame();
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        return condition();
    };
    const auto scratch = fs::path(stage.output) / "collection-check";
    if (!expect(fs::create_directory(scratch), "test directory must be fresh")) return;
    services.collection_settings = (scratch / "settings.json").string();
    const auto& file = services.collection_settings;
    constexpr auto first_profile = "11111111111111111111111111111111";
    constexpr auto second_profile = "22222222222222222222222222222222";
    if (!expect(Eden::Settings::WriteWhole({{"profiles", {{"first", first_profile}, {"current", first_profile}}}}, file),
                "profile fixture could not be saved")) return;
    services.has_server = false;
    const auto nearby = services.games();
    if (!expect(!nearby.empty(), "Switch game fixture missing")) return;
    const auto switch_game = nearby.front();
    auto classic = switch_game;
    classic.system = System::nes;
    classic.name = "Original Orchard NES";
    classic.file = Nightshade::Systems::Key({System::nes, "test-usb", "Original Orchard.nes"});
    classic.title_id = 0;
    classic.format = "NES";
    services.extra_games = {classic};
    if (!expect(Eden::SaveRecentGame(switch_game.file, file), "recent game fixture could not be saved")) return;
    const auto start = [&] {
        stage.restart();
        stage.wait(1.0f);
        stage.press({Key::r1});
        return wait_for([&] { return stage.launcher->library_shown() > 1; });
    };
    const auto toolbar = [&] {
        for (int i = 0; i < 12; ++i) stage.press({Key::up});
    };
    const auto browse = [&] {
        toolbar();
        for (int i = 0; i < 6; ++i) stage.press({Key::right});
        stage.press({Key::cross});
        stage.wait(0.3f);
        stage.render();
        return expect(glGetError() == GL_NO_ERROR, "collections view did not render cleanly");
    };
    const auto search = [&](const std::string& name) {
        toolbar();
        for (int i = 0; i < 6; ++i) stage.press({Key::left});
        services.typed_search = name;
        const auto heard_before = stage.heard.size();
        stage.press({Key::cross});
        return wait_for([&] {
            const auto first = stage.heard.begin() + heard_before;
            return stage.launcher->library_shown() == 1 &&
                std::find(first, stage.heard.end(), pe::audio::Cue::saved) != stage.heard.end();
        });
    };
    const auto members = [&] {
        const auto groups = services.collections();
        if (!groups || groups->size() != 1 || groups->front().name != "Weekend group") return std::vector<std::string>{};
        return groups->front().games;
    };
    if (!expect(start(), "library did not load") || !browse()) return;
    services.typed_collection_name = "  Weekend group  ";
    stage.press({Key::down, Key::cross});
    if (!expect(wait_for([&] { const auto groups = services.collections(); return groups && groups->size() == 1; }),
                "keyboard did not create the named collection")) return;
    stage.press({Key::cross});
    if (!expect(stage.launcher->library_shown() == 0, "new collection did not start empty") || !browse()) return;
    stage.press({Key::up, Key::cross}); // Clear the collection filter.
    if (!expect(search(classic.name), "search did not isolate the NES game")) return;
    stage.press({Key::options, Key::up, Key::cross, Key::cross});
    if (!expect(members() == std::vector<std::string>{classic.file}, "classic Game details did not add the stable key")) return;
    stage.press({Key::circle, Key::circle});
    if (!expect(search(switch_game.name), "search did not isolate the Switch game")) return;
    stage.press({Key::options});
    const int collections_row = services.frame_gen_state() == 0 && services.mihawkgen_state() == 0 ? 9 : 10;
    for (int i = 0; i < collections_row; ++i) stage.press({Key::down});
    stage.press({Key::cross, Key::cross});
    if (!expect(members() == std::vector<std::string>{classic.file, switch_game.file}, "Switch Quick settings did not add the second game")) return;
    stage.press({Key::circle, Key::circle});
    if (!browse()) return;
    stage.press({Key::down, Key::cross});
    if (!expect(stage.launcher->library_shown() == 2, "collection browse did not display both console types")) return;

    services.removed.push_back(classic.file);
    if (!expect(start(), "repeat launch did not load the library") || !browse()) return;
    stage.press({Key::down, Key::cross});
    if (!expect(stage.launcher->library_shown() == 1 && members().size() == 2,
                "an offline drive should hide its game without dropping its collection key")) return;
    stage.press({Key::options});
    for (int i = 0; i < collections_row; ++i) stage.press({Key::down});
    stage.press({Key::cross, Key::cross});
    if (!expect(stage.launcher->library_shown() == 0 && members() == std::vector<std::string>{classic.file},
                "removing a game did not update both the filtered Library and settings")) return;
    expect(Eden::LoadRecentGames(file) == std::vector<std::string>{switch_game.file} && services.favorite_files.empty(),
           "collection writes changed an existing Library list");
    expect(services.create_collection("weekend GROUP", {}) == Result::duplicate &&
           services.create_collection("", {}) == Result::invalid_name &&
           services.set_collection_membership("Weekend group", "../other.nes", true) == Result::unavailable,
           "collection validation accepted invalid membership or a duplicate name");
    auto whole = Eden::Settings::LoadWhole(file);
    whole["profiles"]["current"] = second_profile;
    if (!expect(Eden::Settings::WriteWhole(whole, file), "second profile could not be selected")) return;
    const auto second_group = services.collections();
    expect(second_group && second_group->empty(), "collections leaked between profiles");
    expect(services.create_collection("Another group", {}) == Result::saved, "second profile could not save its own collection");
    whole = Eden::Settings::LoadWhole(file);
    whole["profiles"]["current"] = first_profile;
    expect(Eden::Settings::WriteWhole(whole, file) && members() == std::vector<std::string>{classic.file},
           "writing a second profile changed the first one");
    expect(fs::create_directory(file + ".tmp") && services.create_collection("Write check", {}) == Result::unavailable &&
           members() == std::vector<std::string>{classic.file} && fs::remove(file + ".tmp"),
           "failed publication did not preserve the previous collection");
    whole["library"]["collections"] = false;
    expect(Eden::Settings::WriteWhole(whole, file) && !services.collections() &&
           services.create_collection("Repair check", {}) == Result::unavailable && Eden::Settings::LoadWhole(file) == whole,
           "corruption guard overwrote the settings");
    if (stage.ok) std::fprintf(stderr, "PASS: collection creation, two console types, removal, restart, drive absence, profile isolation and corruption guard\n");
}

void check_compatibility_reports(Stage& stage) {
    namespace fs = std::filesystem;
    using namespace Nightshade::Compatibility;
    using Nightshade::Systems::System;
    const auto check = [&](bool match, const char* description) {
        if (!match) { stage.ok = false; std::fprintf(stderr, "error: reports: %s\n", description); }
        return match;
    };
    const auto folder = fs::path(stage.output) / "local-report-check";
    if (!check(fs::create_directory(folder), "test directory must be fresh")) return;
    const auto read = [](const fs::path& path) {
        std::ifstream stream(path, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>());
    };
    const auto report_file = folder / kExportName;
    const auto staging = folder / (std::string(kExportName) + ".pending");
    Digest digest{};
    digest.fill(0xab);
    const Draft report{System::nes, {ContentKind::game_bytes, digest}};
    constexpr std::string_view release = "01.500.000";
    constexpr auto menu = pe::ui::kDefaultMenuBinding;
    const auto render = [&](const pe::ui::CompatibilityPrompt& prompt) {
        stage.list.clear();
        prompt.Draw(stage.list, stage.fonts);
        stage.batch.sync_font_texture(stage.fonts.texture, *stage.fonts.font);
        stage.batch.draw(stage.list, pe::gfx::fit_viewport(stage.width, stage.height), stage.width, stage.height);
        return !stage.list.instances().empty() && glGetError() == GL_NO_ERROR;
    };
    {
        pe::ui::CompatibilityPrompt prompt(report, release, folder.string(), menu);
        check(prompt.Open() && render(prompt) && !fs::exists(report_file), "opening preview wrote or failed to draw a report");
        prompt.Press(Key::cross); // Initial focus is Not now.
        check(!prompt.Open() && !fs::exists(report_file), "default selection exported a report");
    }
    {
        pe::ui::CompatibilityPrompt prompt(report, release, folder.string(), menu);
        prompt.Press(Key::down); prompt.Press(Key::down); prompt.Press(Key::cross);
        check(prompt.Open() && !fs::exists(report_file), "an unselected outcome permitted export");
        prompt.Press(Key::right); prompt.Press(Key::right); // choose issues
        const auto preview = prompt.Preview();
        auto fields = nlohmann::json::parse(preview, nullptr, false);
        std::string expected_id;
        for (unsigned i = 0; i < digest.size(); ++i) expected_id += "ab";
        check(preview.size() <= kMaxReportBytes && fields == nlohmann::json{
            {"schema", "nightshade-compatibility/1"}, {"release", release}, {"system", "nes"}, {"core", "fceumm"},
            {"content_type", "game-sha256"}, {"content_id", expected_id}, {"outcome", "issues"}},
            "report fields or selected outcome were not exact");
        prompt.Press(Key::down);
        check(render(prompt) && !fs::exists(report_file), "preview selection performed publication");
        check(fs::create_directory(staging), "export failure fixture could not be prepared");
        prompt.Press(Key::cross);
        check(prompt.Open() && !fs::exists(report_file) && fs::is_directory(staging), "failed export published or removed staging");
        fs::remove(staging);
        prompt.Press(Key::cross);
        check(prompt.Open() && read(report_file) == preview && render(prompt), "export bytes differed from the shown report");
        struct stat info{};
        check(::stat(report_file.c_str(), &info) == 0 && (info.st_mode & 0777) == 0600, "export permissions were not local-only");
        prompt.Press(Key::cross);
        check(!prompt.Open(), "export completion could not be dismissed");
    }
    {
        std::vector<std::pair<std::string, std::string>> submitted;
        pe::ui::CompatibilityPrompt prompt(report, release, folder.string(), menu,
            [&](const std::string& bytes, const std::string& receipt, const std::atomic<bool>& stop) {
                submitted.emplace_back(bytes, receipt);
                return submitted.size() > 1 && !stop.load();
            }, "https://compatibility.example");
        for (int i = 0; i < 3; ++i) prompt.Press(Key::down);
        prompt.Press(Key::cross); // An outcome is needed before sending.
        prompt.Press(Key::right);
        const auto expected = prompt.Preview();
        prompt.Press(Key::down);
        prompt.Press(Key::down);
        check(prompt.Open() && render(prompt) && submitted.empty(),
              "review and outcome selection must not submit the report");
        prompt.Press(Key::cross);
        const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(3);
        while (prompt.Open() && std::chrono::steady_clock::now() < until) {
            prompt.Tick();
            prompt.Press(Key::cross);
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        if (check(!prompt.Open(), "send, failed response retry, and completion did not finish")) {
            check(submitted.size() == 2 && submitted[0] == submitted[1] &&
                      submitted[0].first == expected && submitted[0].second.size() == 32,
                  "one explicit send and retry changed approved bytes or idempotency receipt");
            check(read(report_file) == Encode(report, release, Outcome::issues), "public send changed local export");
        }
    }
    auto remapped = menu;
    std::swap(remapped[0], remapped[2]);
    pe::ui::CompatibilityPrompt dismissed(report, release, folder.string(), remapped);
    dismissed.Press(Key::cross);
    check(dismissed.Open(), "the prompt bypassed menu keybinds");
    dismissed.Press(Key::square);
    check(!dismissed.Open() && read(report_file) == Encode(report, release, Outcome::issues), "mapped dismissal changed the export");
    check(fs::create_directory(staging) && !Export(folder.string(), report, release, Outcome::played) &&
          read(report_file) == Encode(report, release, Outcome::issues) && fs::remove(staging),
          "failed replacement altered the previous explicit export");
    check(Encode(report, "account/name", Outcome::played).empty() && Encode(report, release, static_cast<Outcome>(99)).empty(),
          "untrusted release or outcome escaped schema validation");
    Digest no_build{};
    check(!SwitchDraft(no_build) && !SwitchDraft(std::span(digest).first(8)), "invalid Switch content made a report");
    const auto switch_report = SwitchDraft(digest);
    check(switch_report && switch_report->content.digest != digest &&
          Encode(*switch_report, release, Outcome::played).find("switch-build-sha256") != std::string::npos,
          "the Switch build identity was not separately derived and labeled");

    // A save-state fingerprint still binds the whole CUE. The compatibility
    // identifier uses only framed track bytes, even if the owner renames them.
    const auto cue = [&](std::string_view track) {
        std::ofstream(folder / "Diagnostic.cue") << "REM private-note\nFILE \"" << track << "\" BINARY\nTRACK 01 MODE1/2352\nINDEX 01 00:00:00\n";
    };
    std::ofstream(folder / "my-name-01.bin", std::ios::binary) << "original diagnostic track bytes";
    std::string problem;
    Content first{}, renamed{}, changed{};
    cue("my-name-01.bin");
    const auto old_disc = Nightshade::Systems::InspectDiscMedia(folder / "Diagnostic.cue", System::ps1, problem, &first);
    fs::rename(folder / "my-name-01.bin", folder / "different-name.bin");
    cue("different-name.bin");
    const auto new_disc = Nightshade::Systems::InspectDiscMedia(folder / "Diagnostic.cue", System::ps1, problem, &renamed);
    std::ofstream(folder / "different-name.bin", std::ios::binary | std::ios::app) << 'x';
    const auto changed_disc = Nightshade::Systems::InspectDiscMedia(folder / "Diagnostic.cue", System::ps1, problem, &changed);
    check(old_disc && new_disc && changed_disc && old_disc != new_disc && first.kind == ContentKind::disc_tracks &&
          first.digest == renamed.digest && first.digest != changed.digest, "CUE filenames altered the report identity or changed bytes did not");
    if (stage.ok) std::fprintf(stderr, "PASS: compatibility default dismissal, exact bounded preview, explicit local export and send, retry receipt, retention on failure and content identity\n");
}

void opening_tour(Stage &s)
{
    s.services.connected_controllers = 0b0001;
    s.restart(true);
    s.wait(4.5f);
}

// A walk through the launcher, one frame per call of frame().
void tour(Stage &s)
{
    s.services.connected_controllers = 0b0001;
    s.restart(true);
    s.wait(2.0f);
    // A second controller is switched on, then a third.
    s.services.connected_controllers = 0b0011;
    s.wait(1.2f);
    s.services.connected_controllers = 0b0111;
    s.wait(1.4f);
    // Home: the two actions, the recent games.
    s.press({Key::right, Key::left, Key::down, Key::right, Key::right, Key::left, Key::up}, 0.32f);
    s.wait(0.5f);
    // The Library: along the covers, then one game's settings.
    s.press({Key::r1}, 1.0f);
    s.press({Key::right, Key::right, Key::down, Key::right, Key::down, Key::up, Key::left}, 0.26f);
    s.press({Key::triangle}, 0.9f);
    s.press({Key::down}, 0.4f);
    s.press({Key::cross}, 0.5f);
    s.press({Key::right, Key::down, Key::right}, 0.4f);
    s.press({Key::circle}, 0.5f);
    s.press({Key::down, Key::down}, 0.35f);
    s.press({Key::circle}, 0.8f);
    // Multiplayer, then Settings and one of its dialogs.
    s.press({Key::r1}, 1.0f);
    s.press({Key::down, Key::up}, 0.4f);
    s.press({Key::r1}, 1.0f);
    s.press({Key::right, Key::right, Key::down, Key::left}, 0.3f);
    s.press({Key::cross}, 0.8f);
    s.press({Key::down, Key::right}, 0.4f);
    s.press({Key::circle}, 0.6f);
    // About, the last section: the community beside the setup; then Settings again.
    s.press({Key::r1}, 1.8f);
    s.press({Key::l1}, 0.8f);
    // Back home by the rail, and into the game.
    s.press({Key::left, Key::left}, 0.5f);
    s.press({Key::up, Key::up, Key::up}, 0.3f);
    s.press({Key::cross}, 1.0f);
    s.press({Key::cross});
    s.wait(1.2f);
}

// PE_TOUR=update: the app opens with a newer release listed; the offer, Update now, the download
// and unpacking, and ProsperoEden closing for the update.
void update_tour(Stage &s)
{
    s.services.connected_controllers = 0b0001;
    s.services.update_version = "v1.000.060";
    s.restart(true);
    s.wait(3.4f);
    // What's new: the notes open, scroll down a little at a time, a page, then back.
    s.press({Key::right}, 0.6f);
    s.press({Key::cross}, 1.6f);
    s.press({Key::down}, 0.7f);
    s.press({Key::down}, 0.7f);
    s.press({Key::down}, 0.9f);
    s.press({Key::r1}, 1.2f);
    s.press({Key::r1}, 1.4f);
    s.press({Key::circle}, 0.9f);
    s.press({Key::left}, 0.6f);
    s.press({Key::cross});
    s.wait(10.5f);
}

} // namespace

namespace
{

// Text that did not fit its place at full size, and how it was fitted (the smallest scale seen).
std::map<std::string, std::pair<float, bool>> fits;

void note_fit(std::string_view text, float scale, bool cut)
{
    auto [entry, added] = fits.try_emplace(std::string{text}, scale, cut);
    if (!added)
    {
        entry->second.first = std::min(entry->second.first, scale);
        entry->second.second = entry->second.second || cut;
    }
}

// The catalog reader, the pattern filler and the choice of catalog, checked before anything is drawn.
bool strings_check()
{
    pe::Catalog catalog;
    const std::size_t count = catalog.load("\xef\xbb\xbf# comment\n"
                                           "msgid \"\"\nmsgstr \"Language: xx\\n\"\n\n"
                                           "#. note\n#: file.cpp\n"
                                           "msgid \"Back\"\r\nmsgstr \"Voltar\"\r\n\n"
                                           "msgid \"Say \\\"{0}\\\" twice\"\n"
                                           "msgstr \"\"\n\"Diga \\\"{0}\\\" \"\n\"duas vezes\"\n\n"
                                           "msgid \"Untranslated\"\nmsgstr \"\"\n");
    const auto same = [](const std::vector<std::string> &left, std::initializer_list<const char *> right)
    { return std::equal(left.begin(), left.end(), right.begin(), right.end(),
                        [](const std::string &a, const char *b) { return a == b; }); };
    const bool ok =
        count == 2 && catalog.find("Back") == "Voltar" &&
        catalog.find("Say \"{0}\" twice") == "Diga \"{0}\" duas vezes" &&
        catalog.find("Untranslated") == "Untranslated" && catalog.find("Missing") == "Missing" &&
        pe::fill("{0} OF {1}", {"3", "12"}) == "3 OF 12" && pe::fill("{1}{0}{2}", {"a", "b"}) == "ba" &&
        pe::fill("{x} {0", {"a"}) == "{x} {0" &&
        same(pe::catalog_candidates("fr-CA"), {"fr-CA", "fr-FR"}) &&
        same(pe::catalog_candidates("pt-PT"), {"pt-PT", "pt-BR"}) &&
        same(pe::catalog_candidates("es-419"), {"es-419", "es-ES"}) &&
        same(pe::catalog_candidates("de-DE"), {"de-DE"}) && pe::catalog_candidates("en-GB").empty() &&
        pe::catalog_candidates("en-US").empty() && pe::catalog_candidates("").empty();
    if (!ok)
        std::fprintf(stderr, "error: the launcher's text functions fail their check\n");
    return ok;
}

} // namespace

int main(int argc, char **argv)
{
    if (argc < 3)
    {
        std::fprintf(stderr, "usage: %s <ui assets dir> <output dir> [--tour] [width height]\n",
                     argv[0]);
        return 2;
    }
    const std::string assets = argv[1];
    const std::string output = argv[2];
    int argument = 3;
    const bool make_tour = argc > argument && std::strcmp(argv[argument], "--tour") == 0;
    if (make_tour)
        ++argument;
    const int width = argc > argument + 1 ? std::atoi(argv[argument]) : 1920;
    const int height = argc > argument + 1 ? std::atoi(argv[argument + 1]) : 1080;

    if (!open_context())
    {
        std::fprintf(stderr, "no surfaceless EGL OpenGL 4.5 context\n");
        return 1;
    }
    std::fprintf(stderr, "GL %s / %s\n", reinterpret_cast<const char *>(glGetString(GL_VERSION)),
                 reinterpret_cast<const char *>(glGetString(GL_RENDERER)));
    pe::gfx::set_glsl_prefix("#version 450 core\n");

    if (!strings_check())
        return 1;
    // PE_LANG=<tag>: the launcher in that language, as on a console set to it.
    if (const char *language = std::getenv("PE_LANG"); language != nullptr && language[0] != 0)
    {
        std::string used;
        for (const std::string &candidate : pe::catalog_candidates(language))
        {
            std::string catalog;
            if (pe::read_file(assets + "/lang/" + candidate + ".po", &catalog) &&
                pe::catalog().load(catalog) > 0)
            {
                used = candidate;
                break;
            }
        }
        std::fprintf(stderr, "language %s: catalog %s, %zu texts\n", language,
                     used.empty() ? "none (English)" : used.c_str(), pe::catalog().size());
        pe::ui::set_fit_report(note_fit);
    }

    pe::gfx::Font font;
    std::string font_data;
    if (!pe::read_file(assets + "/fonts/montserrat-medium.pefont", &font_data) ||
        !font.load(font_data))
    {
        std::fprintf(stderr, "cannot load the font: %s\n", font.error().c_str());
        return 1;
    }
    // The console's fonts for the scripts the baked one lacks (PE_SYSTEM_FONTS: copies of them).
    {
        const char *language = std::getenv("PE_LANG");
        const std::string tag = language != nullptr && language[0] != 0 ? language : "en-US";
        for (const std::string &folder : pe::gfx::system_font_folders())
        {
            std::vector<std::string> files = pe::gfx::system_font_files(folder, tag);
            if (files.empty())
                continue;
            std::fprintf(stderr, "system fonts: %zu files in %s\n", files.size(), folder.c_str());
            font.use_system_fonts(std::move(files), tag);
            break;
        }
        if (!pe::catalog().every([&font](std::string_view text) { return font.can_draw(text); }))
        {
            std::fprintf(stderr, "error: the catalog has characters no font here has; on the console the "
                                 "launcher would stay English (PE_SYSTEM_FONTS names a folder with the "
                                 "console's fonts)\n");
            return 1;
        }
    }
    pe::gfx::GlBatch batch;
    if (!batch.init())
        return 1;

    GLuint framebuffer = 0;
    GLuint color = 0;
    glGenFramebuffers(1, &framebuffer);
    glGenRenderbuffers(1, &color);
    glBindRenderbuffer(GL_RENDERBUFFER, color);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, width, height);
    glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, color);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
        return 1;

    pe::host::FakeServices services(output);
    // PE_LOOK=large,contrast,calm: the accessibility settings, in any combination.
    if (const char *wanted = std::getenv("PE_LOOK"); wanted != nullptr)
    {
        const std::string_view names{wanted};
        pe::ui::Preferences preferences = services.preferences();
        preferences.large_text = names.find("large") != std::string_view::npos;
        preferences.high_contrast = names.find("contrast") != std::string_view::npos;
        preferences.reduce_motion = names.find("calm") != std::string_view::npos;
        services.set_preferences(preferences);
    }
    // PE_THEME=slate: the tour in another of the build's themes. Without it, Canopy: the tour's
    // walks and checks follow Canopy's layout, whichever theme a new install starts with.
    {
        const char *theme = std::getenv("PE_CHECK_COLLECTIONS") || std::getenv("PE_CHECK_CONTINUE") ||
                            std::getenv("PE_CHECK_RECOVERY") || std::getenv("PE_CHECK_MOTION") ||
                            std::getenv("PE_CHECK_VITA") ? "nightly" : std::getenv("PE_THEME");
        pe::ui::Preferences preferences = services.preferences();
        preferences.theme = theme != nullptr && theme[0] != 0 ? theme : "canopy";
        // The card naming the community shows once, at a first start: only where the screens ask
        // for it (23b), not over every start of the walk.
        preferences.community_seen = true;
        services.set_preferences(preferences);
    }
    pe::ui::Textures textures(batch, services);
    pe::ui::use_theme(services.preferences().theme);
    if (!textures.load_art(assets))
        std::fprintf(stderr, "warning: launcher art is incomplete\n");
    // The console's launch picture, three folders up from the launcher's assets in the source
    // tree, for the opening.
    if (!textures.load_splash(assets + "/../../../sce_sys/pic0.dds"))
        std::fprintf(stderr, "warning: no launch picture; the launcher opens without its opening\n");
    textures.set_output_scale(static_cast<float>(width) / 1920.0f);

    // PE_SPECIMEN=<file>: instead of the screens, one picture of the file's lines of text (a line
    // starting with "W " is wrapped to a column), to look at a script or a translation closely.
    if (const char *specimen = std::getenv("PE_SPECIMEN"); specimen != nullptr && specimen[0] != 0)
    {
        std::string lines;
        if (!pe::read_file(specimen, &lines))
        {
            std::fprintf(stderr, "cannot read %s\n", specimen);
            return 1;
        }
        const std::uint32_t texture = batch.create_font_texture(font);
        pe::gfx::DrawList list;
        list.rounded_rect({0.0f, 0.0f, 1920.0f, 1080.0f}, 0.0f, pe::ui::th().panel);
        float x = 40.0f;
        float y = 60.0f;
        const float size = 30.0f;
        const float pitch = 44.0f;
        const float column = 900.0f;
        const auto advance = [&]
        {
            y += pitch;
            if (y > 1060.0f)
            {
                y = 60.0f;
                x += column + 40.0f;
            }
        };
        for (std::size_t start = 0; start < lines.size();)
        {
            std::size_t end = lines.find('\n', start);
            if (end == std::string::npos)
                end = lines.size();
            std::string_view line{lines.data() + start, end - start};
            start = end + 1;
            if (!line.empty() && line.back() == '\r')
                line.remove_suffix(1);
            if (line.substr(0, 2) == "W ")
            {
                for (const std::string &part : font.wrap(line.substr(2), size, column))
                {
                    list.rounded_rect({x, y - size, column, pitch - 6.0f}, 4.0f, pe::ui::th().row);
                    list.text(font, texture, part, x, y, size, pe::ui::th().text);
                    advance();
                }
                continue;
            }
            if (line.substr(0, 2) == "F ")
            {
                // Cut to a narrow place, as a long title is.
                list.rounded_rect({x, y - size, 420.0f, pitch - 6.0f}, 4.0f, pe::ui::th().row);
                list.text(font, texture, font.fit(line.substr(2), size, 420.0f), x, y, size, pe::ui::th().text);
                advance();
                continue;
            }
            list.text(font, texture, line, x, y, size, pe::ui::th().text);
            list.text(font, texture, line, x + column, y, 20.0f, pe::ui::th().accent, pe::gfx::Align::right);
            advance();
        }
        batch.sync_font_texture(texture, font);
        std::vector<unsigned char> pixels(static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4);
        glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        batch.draw(list, pe::gfx::fit_viewport(width, height), width, height);
        glReadPixels(0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
        stbi_flip_vertically_on_write(1);
        const std::string path = output + "/specimen.png";
        const bool written = stbi_write_png(path.c_str(), width, height, 4, pixels.data(), width * 4) != 0;
        std::fprintf(stderr, "specimen: %zu instances, GL error 0x%x, system fonts read: %s\n", list.instances().size(),
                     glGetError(), font.system_fonts_read().c_str());
        return written ? 0 : 1;
    }

    Stage stage{services, textures, {&font, batch.create_font_texture(font)}, batch, width, height,
                output, nullptr, {}, {}, make_tour, true, {}};
    stage.pixels.resize(static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4);
    stbi_flip_vertically_on_write(1);
    if (std::getenv("PE_CHECK_REPORTS")) {
        check_compatibility_reports(stage);
        return stage.ok ? 0 : 1;
    }
    if (std::getenv("PE_CHECK_COLLECTIONS")) {
        check_collections(stage);
        return stage.ok ? 0 : 1;
    }
    if (std::getenv("PE_CHECK_VITA")) {
        check_vita_catalog(stage);
        return stage.ok ? 0 : 1;
    }
    if (std::getenv("PE_CHECK_MAPPING")) {
        check_controller_mapping(stage);
        return stage.ok ? 0 : 1;
    }
    if (std::getenv("PE_CHECK_CONTINUE")) {
        check_continue(stage);
        return stage.ok ? 0 : 1;
    }
    if (std::getenv("PE_CHECK_RECOVERY")) {
        check_graphics_recovery(stage);
        return stage.ok ? 0 : 1;
    }
    if (std::getenv("PE_CHECK_MOTION")) {
        check_launcher_motion(stage);
        return stage.ok ? 0 : 1;
    }
    const char *which_tour = std::getenv("PE_TOUR");
    if (make_tour && which_tour && std::strcmp(which_tour, "update") == 0)
        update_tour(stage);
    else if (make_tour && which_tour && std::strcmp(which_tour, "opening") == 0)
        opening_tour(stage);
    else if (make_tour)
        tour(stage);
    else if (pe::ui::th().showcase) {
        showcase_pictures(stage);
        // Exercise the real screens with a mixed library. No fixture pretends an absent
        // engine can launch: a failed preflight must leave both launchers in the menu.
        auto game = services.games().front();
        game.name = "Pocket Observatory";
        game.file = Nightshade::Systems::Key({Nightshade::Systems::System::gb, "usb", "Pocket Observatory.gb"});
        game.system = Nightshade::Systems::System::gb;
        game.title_id = 0;
        game.format = "GB";
        game.size = "32 KB";
        game.addons.clear();
        game.addons_short.clear();
        game.launch_problem = "Game Boy engine is not included in this development build yet.";
        services.extra_games = {game};
        services.removed.clear();
        services.has_server = false;
        services.setup_ready = true;
        services.launch_error.clear();
        stage.restart();
        stage.wait(2.0f);
        stage.press({Key::r1});
        for (int tries = 0; tries < 600 && stage.launcher->library_shown() == 0; ++tries) {
            stage.frame();
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        stage.wait(1.0f);
        const auto expect = [&](bool good, const char* reason) {
            if (!good) { std::fprintf(stderr, "error: systems: %s\n", reason); stage.ok = false; }
        };
        stage.shoot("M01-all-systems");
        // Up to All, then across Recent, Favorites and the system picker.
        for (int i = 0; i < 20; ++i) stage.press({Key::up});
        stage.press({Key::right, Key::right, Key::right, Key::cross});
        stage.wait(0.8f);
        stage.shoot("M02-system-picker");
        // Game Boy is choice 14, after All and the first thirteen systems.
        stage.press({Key::down, Key::down, Key::down, Key::down, Key::right, Key::right, Key::cross});
        stage.wait(0.8f);
        expect(stage.launcher->library_shown() == 1, "Game Boy filter did not isolate its cartridge");
        stage.shoot("M03-game-boy-library");
        stage.press({Key::options});
        stage.wait(0.8f);
        stage.shoot("M04-system-game-details");
        stage.press({Key::down, Key::cross});
        expect(std::find(services.favorite_files.begin(), services.favorite_files.end(), game.file) != services.favorite_files.end(),
               "system game favorite was not saved by its stable key");
        stage.press({Key::up, Key::cross});
        stage.wait(0.8f);
        expect(stage.launcher->selected_game().empty(), "missing engine was sent to the Switch loader");
        stage.shoot("M05-engine-unavailable");
        const auto finish_cover = [&] {
            for (int i = 0; i < 600 && stage.launcher->cover_art_busy(); ++i) {
                stage.frame(); std::this_thread::sleep_for(std::chrono::milliseconds(5));
            }
            expect(!stage.launcher->cover_art_busy(), "cover operation did not finish");
            stage.wait(.5f);
        };
        const auto show_cover = [&](const char* name, const std::string& path) {
            // Real gameplay draws every frame. This screenshot driver otherwise draws
            // only at capture time, so give its lazy texture queue a frame to load.
            stage.render(); stage.wait(.2f);
            const auto art = textures.cover(path, 500);
            expect(art.texture != 0 && art.width > 0 && art.height > 0, "cover preview texture did not load");
            stage.shoot(name);
        };
        // Cover selection is available even when the catalogued engine cannot run.
        stage.press({Key::up, Key::up, Key::cross});
        expect(stage.launcher->cover_art_open(), "missing engine blocked cover selection");
        stage.press({Key::cross}); finish_cover();
        stage.press({Key::down, Key::cross}); stage.wait(.6f);
        expect(!services.cover_selection(game.file).custom, "preview wrote a cover without applying it");
        show_cover("C01-cover-preview", services.cover_test_root + "/images/01-custom.tga");
        stage.press({Key::circle});
        expect(!services.cover_selection(game.file).custom, "back from preview changed the cover");
        stage.press({Key::cross, Key::cross}); finish_cover();
        stage.press({Key::down, Key::cross, Key::triangle}); finish_cover();
        const auto selected = services.cover_selection(game.file);
        expect(selected.custom && std::filesystem::is_regular_file(selected.path), "custom cover was not persisted");
        auto scanned = services.games();
        auto scanned_game = std::find_if(scanned.begin(), scanned.end(), [&](const auto& g) { return g.file == game.file; });
        expect(scanned_game != scanned.end() && scanned_game->cover == selected.path, "rescan lost custom cover");
        show_cover("C02-cover-saved", selected.path);
        const auto index = Nightshade::CoverArt::Index(services.cover_test_root + "/manual", game.file);
        { std::FILE* guard = std::fopen((index + ".pending").c_str(), "wb");
          expect(guard != nullptr, "could not create failed-commit fixture"); if (guard) std::fclose(guard); }
        stage.press({Key::down, Key::cross, Key::triangle}); finish_cover();
        expect(services.cover_selection(game.file).path == selected.path && std::filesystem::exists(index + ".pending"),
               "failed cover commit replaced the previous selection or staging file");
        show_cover("C03-cover-save-failed", services.cover_test_root + "/images/02-alternative.tga");
        std::filesystem::remove(index + ".pending");
        stage.press({Key::triangle}); finish_cover();
        expect(services.cover_selection(game.file).custom && services.cover_selection(game.file).path != selected.path,
               "cover retry did not replace the image");
        stage.press({Key::square});
        expect(services.cover_selection(game.file).custom, "automatic cover reset lacked confirmation");
        stage.press({Key::square}); finish_cover();
        expect(!services.cover_selection(game.file).custom, "automatic cover was not restored");
        expect(std::filesystem::exists(services.cover_test_root + "/images/01-custom.tga") &&
               std::filesystem::exists(services.cover_test_root + "/images/02-alternative.tga"), "source artwork was removed");
        show_cover("C04-automatic-restored", game.cover);
        stage.press({Key::circle});
        // Settings are blocked for absent engines, but remain reachable when a supported
        // game cannot boot. Opening configuration must never commit a game launch.
        stage.press({Key::up, Key::cross});
        expect(!stage.launcher->done() && !stage.launcher->system_settings_requested(), "missing engine exposed settings");
        services.system_settings_available = true;
        services.extra_games[0].launch_problem = "The required BIOS is missing. Game settings are still available.";
        services.removed.push_back(game.file);
        stage.press({Key::cross});
        expect(!stage.launcher->done(), "disconnected storage exposed settings");
        services.removed.clear();
        const auto commits = services.launch_commits;
        stage.wait(0.8f);
        stage.shoot("M06-settings-from-library");
        stage.press({Key::cross});
        expect(stage.launcher->done() && stage.launcher->system_settings_requested() && stage.launcher->selected_game() == game.file,
               "settings did not preserve its stable system-game identity");
        expect(services.launch_commits == commits, "opening settings committed a game launch");
        // A local Switch entry without readable title metadata still needs a cover action.
        services.extra_games[0].system = Nightshade::Systems::System::switch1;
        services.extra_games[0].file = "Unreadable.nsp";
        services.extra_games[0].name = "AAA Unreadable cartridge";
        services.extra_games[0].launch_problem = "Title metadata could not be read.";
        stage.restart(); stage.wait(2.0f); stage.press({Key::r1});
        for (int i = 0; i < 600 && stage.launcher->library_shown() == 0; ++i) {
            stage.frame(); std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        // Enter the fixture by its name so the test does not depend on the restored grid focus.
        for (int i = 0; i < 20; ++i) stage.press({Key::up});
        services.typed_search = "AAA Unreadable cartridge";
        stage.press({Key::left, Key::cross});
        for (int i = 0; i < 600 && stage.launcher->library_shown() != 1; ++i) {
            stage.frame(); std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        expect(stage.launcher->library_shown() == 1, "search did not isolate the Switch metadata fixture");
        stage.press({Key::options, Key::up, Key::up, Key::cross});
        expect(stage.launcher->cover_art_open(), "missing Switch title ID blocked cover art");
        stage.wait(.5f); stage.render(); stage.wait(.2f);
        stage.shoot("C05-cover-without-title-metadata");
        stage.press({Key::cross, Key::circle}); finish_cover();
        expect(!stage.launcher->cover_art_open() && !services.cover_selection("Unreadable.nsp").custom,
               "cancelling folder browsing changed a cover or kept the browser open");
        expect(services.launch_commits == commits && !stage.launcher->done(), "cover browser committed a launch");

        // Additional folders are discovered through the system picker and require a choice.
        const auto nes = Nightshade::Systems::System::nes;
        const std::string nes_folder = "/mnt/usb0/ROMs/NES";
        services.extra_games.clear();
        stage.restart(); stage.wait(2.0f); stage.press({Key::r1});
        const auto wait_for = [&](const auto& condition) {
            for (int i = 0; i < 600 && !condition(); ++i) {
                stage.frame(); std::this_thread::sleep_for(std::chrono::milliseconds(5));
            }
            return condition();
        };
        expect(wait_for([&] { return stage.launcher->library_shown() > 0; }), "library did not load before folder discovery");
        const auto open_system_picker = [&] {
            for (int i = 0; i < 20; ++i) stage.press({Key::up});
            for (int i = 0; i < 6; ++i) stage.press({Key::left});
            stage.press({Key::right, Key::right, Key::right, Key::right, Key::cross});
        };
        open_system_picker();
        stage.press({Key::down, Key::down, Key::right, Key::right, Key::triangle});
        stage.wait(.4f);
        stage.shoot("F01-manage-game-folders");
        stage.press({Key::cross, Key::down, Key::cross,
                     Key::down, Key::down, Key::down, Key::cross, Key::down, Key::cross});
        stage.wait(.4f);
        stage.shoot("F02-browse-game-folders");
        stage.press({Key::square});
        expect(wait_for([&] { return !stage.launcher->game_folders_scanning(); }), "folder discovery did not finish");
        expect(stage.launcher->suggested_game_folders() == 2 && services.managed_game_folders(nes).empty(),
               "folder discovery did not find both candidates or it saved a folder before approval");
        stage.wait(.4f);
        stage.shoot("F03-found-game-folders");
        stage.press({Key::cross});
        const auto accepted = services.managed_game_folders(nes);
        expect(accepted.size() == 1 && accepted[0].path == nes_folder, "approving the NES folder did not save that exact path");
        stage.press({Key::circle, Key::circle, Key::circle, Key::cross});
        expect(wait_for([&] { return stage.launcher->library_shown() == 3; }), "saved folder did not refresh the NES library");
        stage.wait(.4f);
        stage.shoot("F04-discovered-games-in-library");
        open_system_picker();
        stage.press({Key::triangle, Key::down, Key::triangle});
        expect(services.phone_test_starts == 0, "phone transfer is not off by default");
        services.phone_test_enabled = true;
        stage.press({Key::triangle});
        expect(services.phone_test_starts == 1 && services.phone_test_system == nes &&
                   services.phone_test_directory == nes_folder, "phone transfer lost the selected game folder");
        stage.wait(.4f);
        stage.shoot("F07-phone-transfer");
        stage.press({Key::circle});
        expect(services.phone_test_stops == 1, "closing the QR screen left an open transfer");
        services.phone_test_enabled = false;
        stage.press({Key::cross});
        expect(services.managed_game_folders(nes).size() == 1, "first remove press changed the saved folders");
        stage.wait(.4f);
        stage.shoot("F05-confirm-folder-removal");
        stage.press({Key::circle, Key::cross, Key::cross});
        expect(services.managed_game_folders(nes).empty(), "confirming removal did not forget the selected folder");
        stage.press({Key::circle, Key::circle});
        expect(wait_for([&] { return stage.launcher->library_shown() == 0; }), "forgotten folder still appears in the library");
        expect(services.launch_commits == commits && !stage.launcher->done(), "folder management started a game");

        // A filesystem change arriving outside the launcher is picked up by its next timed scan.
        expect(wait_for([&] { return !stage.launcher->library_scanning(); }), "explicit folder rescan did not finish");
        open_system_picker();
        services.library_refresh_period = std::chrono::seconds{1};
        const auto scan_count = services.library_scan_count.load();
        std::string folder_error;
        expect(services.change_game_folder(nes, nes_folder, true, folder_error),
               "could not simulate an external game folder change");
        stage.wait(2.0f);
        expect(services.library_scan_count == scan_count, "timed scan ran while the one-system picker was open");
        stage.press({Key::circle});
        expect(wait_for([&] { return stage.launcher->library_shown() == 3; }),
               "timed scan did not discover the folder without losing the active NES filter");
        services.library_refresh_period = {};
        stage.wait(.4f);
        stage.shoot("F06-timed-library-refresh");
        expect(services.launch_commits == commits && !stage.launcher->done(), "timed library refresh started a game");
    }
    else
        pictures(stage);
    std::fprintf(stderr, "cues heard: %zu\n", stage.heard.size());
    std::fprintf(stderr, "system fonts read: %s\n", font.system_fonts_read().c_str());
    for (const auto &[text, fit] : fits)
        std::fprintf(stderr, "%s %.2f: %s\n", fit.second ? "cut" : "shrunk", fit.first, text.c_str());
    return stage.ok ? 0 : 1;
}

#endif
