// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#include "pe/ui/launcher.hpp"
#include "pe/ui/launch_commit.hpp"
#include <algorithm>
#include <array>

namespace pe::ui {
using audio::Cue;
namespace {
constexpr Rect kPanel{210.0f, 106.0f, 1500.0f, 850.0f};
constexpr int kColumns = 3;
constexpr int kChoices = static_cast<int>(Nightshade::Systems::kSystems.size()) + 1;
constexpr int kVisibleRows = 8;
constexpr int kRows = (kChoices + kColumns - 1) / kColumns;
constexpr float kSetupRowPitch = 61.0f;

const char* SystemStatusText(Nightshade::Systems::Status status) {
    using Nightshade::Systems::Status;
    switch (status) {
    case Status::console_verified: return TR("Runs on PS5");
    case Status::development: return TR("In development");
    case Status::planned: return TR("Planned");
    }
    return TR("Planned");
}
}
void Launcher::open_systems() {
    system_choice_ = screen_ == Screen::files ? 2 : library_system_;
    modal_ = modal_shown_ = Modal::systems;
    message_.clear();
    popup_.clear();
    cue(Cue::modal_open);
}
void Launcher::press_systems(Key key) {
    int next = system_choice_;
    switch (key) {
    case Key::circle: close_modal(); return;
    case Key::square:
        if (system_choice_ > 0) open_system_setup();
        return;
    case Key::triangle:
        if (system_choice_ > 0) {
            const auto system = Nightshade::Systems::kSystems[static_cast<std::size_t>(system_choice_ - 1)].system;
            if (system != Nightshade::Systems::System::switch1) open_game_folders(system);
        }
        return;
    case Key::up: next -= kColumns; break;
    case Key::down: next += kColumns; break;
    case Key::left: if (next % kColumns != 0) --next; break;
    case Key::right: if (next % kColumns != kColumns - 1) ++next; break;
    case Key::cross:
        if (screen_ == Screen::files) {
            if (system_choice_ > 1)
                open_game_folders(Nightshade::Systems::kSystems[static_cast<std::size_t>(system_choice_ - 1)].system);
            else
                close_modal();
            return;
        }
        library_system_ = system_choice_;
        filter_library();
        close_modal();
        library_header_ = library_view_.empty() ? kLibrarySystems : -1;
        cue(Cue::toggle);
        return;
    default: return;
    }
    next = std::clamp(next, 0, kChoices - 1);
    if (next != system_choice_) { system_choice_ = next; cue(Cue::focus); }
}
void Launcher::draw_systems(Canvas& c, float opened) {
    const Theme& t = th();
    c.list.push_opacity(opened);
    glass(c, kPanel, t.radius_card, t.panel.with_alpha(0.98f), t.accent.with_alpha(0.5f), 1.0f);
    text_fit(c, tr("Choose a system"), kPanel.x + 40.0f, 176.0f, 40.0f, t.title, kPanel.w - 80.0f);
    std::array<std::size_t, Nightshade::Systems::kSystems.size()> counts{};
    for (const Game& game : games_) {
        const auto index = static_cast<std::size_t>(game.system);
        if (index < counts.size()) ++counts[index];
    }
    const int first_row = std::clamp(system_choice_ / kColumns - kVisibleRows / 2, 0,
                                     std::max(0, kRows - kVisibleRows));
    const int end = std::min(kChoices, (first_row + kVisibleRows) * kColumns);
    constexpr float pitch_x = 474.0f, pitch_y = 82.0f;
    for (int i = first_row * kColumns; i < end; ++i) {
        const Rect row{kPanel.x + 40.0f + (i % kColumns) * pitch_x,
                       212.0f + (i / kColumns - first_row) * pitch_y, 452.0f, 72.0f};
        const auto* descriptor = i == 0 ? nullptr : &Nightshade::Systems::kSystems[static_cast<std::size_t>(i - 1)];
        const auto count = descriptor ? counts[static_cast<std::size_t>(descriptor->system)] : games_.size();
        const bool focused = system_choice_ == i;
        c.list.rounded_rect(row, 12.0f, (focused ? t.row_focus : t.panel).with_alpha(0.9f));
        focus_ring(c, row, 12.0f, focused ? 1.0f : 0.0f);
        text_fit(c, descriptor ? std::string(descriptor->short_name) : tr("All systems"), row.x + 18.0f,
                 row.y + 31.0f, 28.0f, library_system_ == i ? t.accent_pale : t.title, row.w - 36.0f);
        std::string detail = fill(count == 1 ? tr("{0} game") : tr("{0} games"), {std::to_string(count)});
        if (descriptor) detail += "  /  " + std::string(tr(SystemStatusText(descriptor->status)));
        text_fit(c, detail, row.x + 18.0f, row.y + 57.0f, 20.0f, t.meta, row.w - 36.0f);
    }
    const bool can_find = system_choice_ > 0 &&
        Nightshade::Systems::kSystems[static_cast<std::size_t>(system_choice_ - 1)].system != Nightshade::Systems::System::switch1;
    Hint hints[4]{{Pad::cross, TR("Select")}, {Pad::circle, TR("Back")}};
    int hint_count = 2;
    if (system_choice_ > 0) hints[hint_count++] = {Pad::square, TR("System setup")};
    if (can_find && screen_ != Screen::files) hints[hint_count++] = {Pad::triangle, TR("Game folders")};
    draw_menu_hints(c, hints, hint_count, kPanel.x + 40.0f, 922.0f, t.copy, kPanel.w - 80.0f);
    c.list.pop_opacity();
}
void Launcher::open_system_setup() {
    const auto system = Nightshade::Systems::kSystems[static_cast<std::size_t>(system_choice_ - 1)].system;
    system_setup_ = services_.system_setup(system);
    system_setup_rows_.visible = system_setup_.storage_problem.empty() ? 5 : 4;
    system_setup_rows_.pitch = kSetupRowPitch;
    system_setup_rows_.wrap = false;
    system_setup_rows_.reset(static_cast<int>(system_setup_.folders.size()), 0);
    open_modal(Modal::system_setup);
}
void Launcher::press_system_setup(Key key) {
    if (key == Key::circle) {
        modal_ = modal_shown_ = Modal::systems;
        cue(Cue::back);
    } else if (key == Key::up || key == Key::down) {
        if (system_setup_rows_.move(key == Key::down ? 1 : -1)) cue(Cue::focus);
    } else if (key == Key::l1 || key == Key::r1) {
        if (system_setup_rows_.page(key == Key::r1 ? 1 : -1)) cue(Cue::focus);
    }
}
void Launcher::draw_system_setup(Canvas& c, float opened) {
    const Theme& t = th();
    const auto& system = Nightshade::Systems::kSystems[static_cast<std::size_t>(system_choice_ - 1)];
    const float left = kPanel.x + 40.0f, width = kPanel.w - 80.0f;
    const Rect folders{left, system_setup_.storage_problem.empty() ? 383.0f : 444.0f, width,
                       system_setup_rows_.visible * kSetupRowPitch};
    c.list.push_opacity(opened);
    glass(c, kPanel, t.radius_card, t.panel.with_alpha(0.98f), t.accent.with_alpha(0.5f), 1.0f);
    text_fit(c, tr("System setup"), left, 182.0f, 40.0f, t.title, width);
    text_fit(c, std::string(system.name) + "  /  " + tr(SystemStatusText(system.status)), left, 232.0f,
             29.0f, t.accent_pale, width);
    text_fit(c, tr("Emulator"), left, 305.0f, 28.0f, t.title, 420.0f);
    text_fit(c, system_setup_.engine_available ? tr("Ready") : tr("Unavailable"), left + 444.0f, 305.0f,
             28.0f, system_setup_.engine_available ? t.copy : t.warning, width - 444.0f);
    text_fit(c, tr("Game folders"), left, 366.0f, 28.0f, t.title, width);
    if (!system_setup_.storage_problem.empty())
        notice_block(c, system_setup_.storage_problem, left, 400.0f, 22.0f, 25.0f, t.warning, width, 2, true);
    if (system_setup_.folders.empty() && system_setup_.storage_problem.empty())
        text_fit(c, tr("None"), left, 432.0f, 26.0f, t.copy, width);
    c.list.push_clip(folders);
    for (int i = system_setup_rows_.first_row(); i <= system_setup_rows_.last_row(); ++i) {
        const auto& folder = system_setup_.folders[static_cast<std::size_t>(i)];
        const Rect row{folders.x, folders.y + i * kSetupRowPitch - system_setup_rows_.scroll(), folders.w - 24.0f, 53.0f};
        const bool focused = i == system_setup_rows_.selected;
        c.list.rounded_rect(row, 12.0f, focused ? t.row_focus : t.row);
        focus_ring(c, row, 12.0f, focused ? 1.0f : 0.0f);
        const float y = baseline(row.y, row.h, 24.0f);
        text_fit(c, folder.path, row.x + 16.0f, y, 24.0f, t.title, row.w - 420.0f);
        text_fit(c, folder.readable ? tr("Ready") : tr("This folder cannot be opened."),
                 row.x + row.w - 384.0f, y, 22.0f, folder.readable ? t.copy : t.warning, 368.0f);
    }
    c.list.pop_clip();
    const bool scrolls = system_setup_rows_.count > system_setup_rows_.visible;
    if (scrolls) scrollbar(c, system_setup_rows_, folders.x + folders.w - 10.0f, folders.y, folders.h);
    if (!system_setup_.firmware.empty()) {
        const float after_folders = folders.y + kSetupRowPitch *
            std::clamp(system_setup_rows_.count, 1, system_setup_rows_.visible) + 44.0f;
        notice_block(c, system_setup_.firmware, left, after_folders, 27.0f, 36.0f,
                     system_setup_.firmware_problem ? t.warning : t.copy, width, 3, true);
    }
    static constexpr Hint hints[]{{Pad::circle, TR("Back")}, {Pad::updown, TR("Browse")}};
    draw_menu_hints(c, hints, scrolls ? 2 : 1, left, 922.0f, t.copy, width);
    c.list.pop_opacity();
}
void Launcher::open_system_game(int index) {
    if (index < 0 || index >= static_cast<int>(games_.size())) return;
    system_game_ = index;
    system_game_action_ = 0;
    modal_ = modal_shown_ = Modal::system_game;
    message_.clear();
    popup_.clear();
    cue(Cue::modal_open);
}
void Launcher::press_system_game(Key key) {
    if (press_phone_transfer(key)) return;
    if (system_game_ < 0 || system_game_ >= static_cast<int>(games_.size())) { close_modal(); return; }
    const Game game = games_[static_cast<std::size_t>(system_game_)];
    const int actions = game.system == Nightshade::Systems::System::switch1 ? 4 : 5;
    switch (key) {
    case Key::circle: close_modal(); return;
    case Key::square:
    case Key::triangle:
        if (services_.phone_save_transfer_available(game.system)) {
            phone_transfer_ = services_.start_phone_save_transfer(game.file, key == Key::square);
            if (phone_transfer_.url.empty()) {
                say(phone_transfer_.error.empty() ? tr("Connection failed") : phone_transfer_.error, true);
                cue(Cue::error);
            } else {
                phone_transfer_system_ = game.system;
                phone_transfer_qr_ = make_qr_code(phone_transfer_.url);
                cue(Cue::open);
            }
        }
        return;
    case Key::up: case Key::down:
        system_game_action_ = (system_game_action_ + (key == Key::down ? 1 : actions-1)) % actions;
        cue(Cue::focus); return;
    case Key::cross:
        if (system_game_action_ == 1) { set_favorite(game.file, !is_favorite(game.file)); return; }
        if (system_game_action_ == actions - 1) { open_collections(game.file); return; }
        if (system_game_action_ == actions - 2) { open_cover_art(game); return; }
        if (system_game_action_ == 2) {
            const auto problem = services_.system_settings_problem(game.file);
            if (!problem.empty()) { say(problem, true); cue(Cue::error); return; }
            // Configuration is not a launch: no history, save sync or game loading screen.
            selected_game_ = game.file;
            system_settings_requested_ = true;
            done_ = true;
            return;
        }
        launch_from_ = {350.0f, 260.0f, 300.0f, 300.0f};
        launch(game.file, game.name, game.cover);
        return;
    default: return;
    }
}
void Launcher::draw_system_game(Canvas& c, float opened) {
    if (draw_phone_transfer(c, opened)) return;
    if (system_game_ < 0 || system_game_ >= static_cast<int>(games_.size())) return;
    const Game& game = games_[static_cast<std::size_t>(system_game_)];
    const Theme& t = th();
    const Rect panel{300.0f, 170.0f, 1320.0f, 720.0f};
    c.list.push_opacity(opened);
    glass(c, panel, t.radius_card, t.panel.with_alpha(0.98f), t.accent.with_alpha(0.5f), 1.0f);
    const Rect art{350.0f, 260.0f, 300.0f, 300.0f};
    if (!cover_case(c, game.cover, art))
        cover(c, game.cover, art, t.radius_card, 1.0f);
    text_fit(c, game.name, 700.0f, 270.0f, 40.0f, t.title, 850.0f);
    const auto& system = Nightshade::Systems::Describe(game.system);
    text_fit(c, std::string(system.name) + "  /  " + game.format + "  /  " + tr(SystemStatusText(system.status)),
             700.0f, 320.0f, 26.0f, t.accent_pale, 850.0f);
    if (!game.size.empty()) text_fit(c, game.size, 700.0f, 362.0f, 24.0f, t.meta, 850.0f);
    const std::string problem = services_.game_launch_problem(game.file);
    if (!problem.empty()) notice_block(c, problem, 700.0f, 412.0f, 26.0f, 36.0f, t.warning, 830.0f, 3, true);
    const int actions = game.system == Nightshade::Systems::System::switch1 ? 4 : 5;
    for (int i = 0; i < actions; ++i) {
        const Rect row{700.0f, 515.0f + i * 58.0f, 830.0f, 51.0f};
        c.list.rounded_rect(row, 14.0f, i == system_game_action_ ? t.row_focus : t.panel);
        focus_ring(c, row, 14.0f, i == system_game_action_ ? 1.0f : 0.0f);
        const char* label = i == 0 ? tr("Play") : i == actions - 1 ? tr("Collections") :
            i == actions - 2 ? tr("Cover art") : i == 2 ? tr("Game settings") :
            is_favorite(game.file) ? tr("Remove from favorites") : tr("Add to favorites");
        text_fit(c, label, row.x + 28.0f, baseline(row.y, row.h, 30.0f), 30.0f, t.title, row.w - 56.0f);
    }
    static constexpr Hint hints[] = {{Pad::cross, TR("Select")}, {Pad::circle, TR("Back")},
                                    {Pad::triangle, TR("Export a copy")}, {Pad::square, TR("Import")}};
    draw_menu_hints(c, hints, services_.phone_save_transfer_available(game.system) ? 4 : 2,
                    350.0f, 848.0f, t.copy, 1200.0f);
    c.list.pop_opacity();
}
} // namespace pe::ui
