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
        library_header_ = library_view_.empty() ? 4 : -1;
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
    static constexpr Hint hints[] = {{Pad::cross, TR("Select")}, {Pad::circle, TR("Back")},
                                     {Pad::triangle, TR("Game folders")}};
    draw_menu_hints(c, hints, can_find && screen_ != Screen::files ? 3 : 2, kPanel.x + 40.0f, 922.0f, t.copy, kPanel.w - 80.0f);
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
    if (system_game_ < 0 || system_game_ >= static_cast<int>(games_.size())) { close_modal(); return; }
    const Game game = games_[static_cast<std::size_t>(system_game_)];
    const int actions = game.system == Nightshade::Systems::System::switch1 ? 3 : 4;
    switch (key) {
    case Key::circle: close_modal(); return;
    case Key::up: case Key::down:
        system_game_action_ = (system_game_action_ + (key == Key::down ? 1 : actions-1)) % actions;
        cue(Cue::focus); return;
    case Key::cross:
        if (system_game_action_ == 1) { set_favorite(game.file, !is_favorite(game.file)); return; }
        if (system_game_action_ == actions-1) { open_cover_art(game); return; }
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
    if (system_game_ < 0 || system_game_ >= static_cast<int>(games_.size())) return;
    const Game& game = games_[static_cast<std::size_t>(system_game_)];
    const Theme& t = th();
    const Rect panel{300.0f, 170.0f, 1320.0f, 720.0f};
    c.list.push_opacity(opened);
    glass(c, panel, t.radius_card, t.panel.with_alpha(0.98f), t.accent.with_alpha(0.5f), 1.0f);
    cover(c, game.cover, {350.0f, 260.0f, 300.0f, 300.0f}, t.radius_card, 1.0f);
    text_fit(c, game.name, 700.0f, 270.0f, 40.0f, t.title, 850.0f);
    const auto& system = Nightshade::Systems::Describe(game.system);
    text_fit(c, std::string(system.name) + "  /  " + game.format + "  /  " + tr(SystemStatusText(system.status)),
             700.0f, 320.0f, 26.0f, t.accent_pale, 850.0f);
    if (!game.size.empty()) text_fit(c, game.size, 700.0f, 362.0f, 24.0f, t.meta, 850.0f);
    const std::string problem = services_.game_launch_problem(game.file);
    if (!problem.empty()) notice_block(c, problem, 700.0f, 412.0f, 26.0f, 36.0f, t.warning, 830.0f, 3, true);
    const int actions = game.system == Nightshade::Systems::System::switch1 ? 3 : 4;
    for (int i = 0; i < actions; ++i) {
        const Rect row{700.0f, 540.0f + i * 65.0f, 830.0f, 58.0f};
        c.list.rounded_rect(row, 14.0f, i == system_game_action_ ? t.row_focus : t.panel);
        focus_ring(c, row, 14.0f, i == system_game_action_ ? 1.0f : 0.0f);
        const char* label = i == 0 ? tr("Play") : i == actions-1 ? tr("Cover art") : i == 2 ? tr("Game settings") : is_favorite(game.file) ? tr("Remove from favorites") : tr("Add to favorites");
        text_fit(c, label, row.x + 28.0f, baseline(row.y, row.h, 30.0f), 30.0f, t.title, row.w - 56.0f);
    }
    static constexpr Hint hints[] = {{Pad::cross, TR("Select")}, {Pad::circle, TR("Back")}};
    draw_menu_hints(c, hints, 2, 350.0f, 848.0f, t.copy, 1200.0f);
    c.list.pop_opacity();
}
} // namespace pe::ui
