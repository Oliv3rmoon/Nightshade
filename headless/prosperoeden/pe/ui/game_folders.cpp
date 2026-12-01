// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#include "pe/ui/launcher.hpp"

#include <algorithm>
#include <chrono>
#include <exception>

namespace pe::ui {
using audio::Cue;
namespace {
constexpr Rect kPanel{300.0f, 132.0f, 1320.0f, 806.0f};
constexpr Rect kRows{340.0f, 320.0f, 1240.0f, 458.0f};
constexpr float kPitch = 64.0f;

std::string Parent(const std::string& path) {
    const auto slash = path.rfind('/');
    return slash == path.npos || slash == 0 ? "/" : path.substr(0, slash);
}
}

void Launcher::open_game_folders(Nightshade::Systems::System system) {
    folder_system_ = system;
    folder_rows_.visible = 7;
    folder_rows_.pitch = kPitch;
    folder_rows_.wrap = false;
    refresh_game_folders();
    modal_ = modal_shown_ = Modal::game_folders;
    cue(Cue::modal_open);
}

void Launcher::refresh_game_folders() {
    folder_mode_ = FolderMode::saved;
    folder_notice_.clear();
    folder_remove_armed_ = false;
    managed_folders_ = services_.managed_game_folders(folder_system_);
    folder_rows_.reset(static_cast<int>(managed_folders_.size()) + 1, 0);
}

bool Launcher::browse_game_folders(const std::string& directory) {
    std::vector<std::string> entries;
    if (!services_.folders(directory, &entries)) {
        folder_notice_ = tr("This folder cannot be opened.");
        cue(Cue::error);
        return false;
    }
    std::erase_if(entries, [](const std::string& entry) {
        return !Nightshade::Systems::ValidRelativePath(entry) || entry.find('/') != entry.npos;
    });
    if (directory != "/") entries.insert(entries.begin(), "..");
    folder_directory_ = directory;
    folder_entries_ = std::move(entries);
    folder_mode_ = FolderMode::browse;
    folder_notice_.clear();
    folder_rows_.reset(static_cast<int>(folder_entries_.size()), 0);
    return true;
}

void Launcher::scan_game_folders() {
    if (folder_directory_ == "/" || folder_scan_.valid()) return;
    folder_notice_.clear();
    folder_stop_ = false;
    try {
        folder_scan_ = std::async(std::launch::async, [this, directory = folder_directory_, system = folder_system_] {
            return services_.discover_game_folders(system, directory, folder_stop_);
        });
        cue(Cue::open);
    } catch (const std::exception&) {
        folder_notice_ = tr("This folder cannot be opened.");
        cue(Cue::error);
    }
}

void Launcher::poll_game_folders() {
    if (!folder_scan_.valid() || folder_scan_.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
        return;
    try {
        auto result = folder_scan_.get();
        if (folder_stop_ || modal_ != Modal::game_folders) return;
        if (!result.error.empty()) {
            folder_notice_ = std::move(result.error);
            cue(Cue::error);
            return;
        }
        folder_results_ = std::move(result);
        folder_mode_ = FolderMode::results;
        folder_rows_.reset(static_cast<int>(folder_results_.folders.size()), 0);
        cue(Cue::open);
    } catch (const std::exception&) {
        if (folder_stop_ || modal_ != Modal::game_folders) return;
        folder_notice_ = tr("This folder cannot be opened.");
        cue(Cue::error);
    }
}

bool Launcher::press_phone_transfer(Key key) {
    if (phone_transfer_.url.empty()) return false;
    if (key == Key::circle) {
        services_.stop_phone_transfer();
        phone_transfer_ = {};
        phone_save_confirm_ = false;
        phone_transfer_qr_ = {};
        library_refresh_pending_ = true;
        cue(Cue::back);
    } else if (key == Key::cross && phone_transfer_.receives_save && services_.phone_save_import_ready()) {
        if (!phone_save_confirm_) {
            phone_save_confirm_ = true;
            cue(Cue::open);
            return true;
        }
        auto [ok, notice] = services_.apply_phone_save_import();
        phone_transfer_ = {};
        phone_save_confirm_ = false;
        phone_transfer_qr_ = {};
        library_refresh_pending_ = true;
        say(std::move(notice), !ok);
        cue(ok ? Cue::saved : Cue::error);
    }
    return true;
}

void Launcher::press_game_folders(Key key) {
    if (press_phone_transfer(key)) return;
    if (key == Key::triangle && folder_mode_ == FolderMode::saved && !folder_remove_armed_ &&
        services_.phone_transfer_available()) {
        const auto row = static_cast<std::size_t>(folder_rows_.selected);
        const auto folder = row > 0 && row <= managed_folders_.size() ? managed_folders_[row - 1].path : std::string{};
        phone_transfer_ = services_.start_phone_transfer(folder_system_, folder);
        if (phone_transfer_.url.empty()) {
            folder_notice_ = phone_transfer_.error.empty() ? tr("Connection failed") : phone_transfer_.error;
            cue(Cue::error);
        } else {
            phone_transfer_system_ = folder_system_;
            phone_transfer_qr_ = make_qr_code(phone_transfer_.url);
            cue(Cue::open);
        }
        return;
    }
    if (folder_scan_.valid()) {
        if (key == Key::circle) folder_stop_ = true;
        return;
    }
    if (key == Key::circle) {
        if (folder_remove_armed_) {
            folder_remove_armed_ = false;
            folder_notice_.clear();
        } else if (folder_mode_ == FolderMode::results) {
            folder_mode_ = FolderMode::browse;
            folder_notice_.clear();
            folder_rows_.reset(static_cast<int>(folder_entries_.size()), 0);
        } else if (folder_mode_ == FolderMode::browse) {
            refresh_game_folders();
        } else {
            modal_ = modal_shown_ = Modal::systems;
        }
        cue(Cue::back);
        return;
    }
    if (key == Key::up || key == Key::down || key == Key::l1 || key == Key::r1) {
        const bool moved = (key == Key::up || key == Key::down) ? folder_rows_.move(key == Key::down ? 1 : -1)
                                                              : folder_rows_.page(key == Key::r1 ? 1 : -1);
        if (moved) {
            folder_notice_.clear();
            folder_remove_armed_ = false;
            cue(Cue::focus);
        }
        return;
    }
    if (folder_mode_ == FolderMode::browse) {
        if (key == Key::square) scan_game_folders();
        if (key == Key::cross && !folder_entries_.empty()) {
            const auto& entry = folder_entries_[static_cast<std::size_t>(folder_rows_.selected)];
            const auto path = entry == ".." ? Parent(folder_directory_) :
                (folder_directory_ == "/" ? "/" : folder_directory_ + "/") + entry;
            if (browse_game_folders(path)) cue(Cue::open);
        }
        return;
    }
    if (key != Key::cross || folder_rows_.count == 0) return;
    const auto row = static_cast<std::size_t>(folder_rows_.selected);
    const bool add = folder_mode_ == FolderMode::results;
    if (!add && row == 0) {
        if (browse_game_folders("/")) cue(Cue::open);
        return;
    }
    if (!add && !folder_remove_armed_) {
        folder_remove_armed_ = true;
        folder_notice_ = tr("Stop using this folder?");
        return;
    }
    const auto& path = add ? folder_results_.folders[row].path : managed_folders_[row - 1].path;
    std::string error;
    const bool saved = services_.change_game_folder(folder_system_, path, add, error);
    // A rename can take effect ahead of a reported storage sync failure.
    library_refresh_pending_ = true;
    if (add) {
        bool added = saved;
        if (!saved) {
            const auto recorded = services_.managed_game_folders(folder_system_);
            added = std::any_of(recorded.begin(), recorded.end(), [&](const auto& root) { return root.path == path; });
        }
        if (added) {
            folder_results_.folders.erase(folder_results_.folders.begin() + static_cast<std::ptrdiff_t>(row));
            folder_rows_.reset(static_cast<int>(folder_results_.folders.size()), static_cast<int>(row));
        }
        if (saved) folder_notice_ = tr("Folder added.");
    } else {
        refresh_game_folders();
    }
    if (!saved) folder_notice_ = error.empty() ? tr("Could not save. Please try again.") : std::move(error);
    cue(saved ? Cue::saved : Cue::error);
}

bool Launcher::draw_phone_transfer(Canvas& c, float opened) {
    if (phone_transfer_.url.empty()) return false;
    const auto& t = th();
    c.list.push_opacity(opened);
    glass(c, kPanel, t.radius_card, t.panel.with_alpha(0.98f), t.accent.with_alpha(0.5f), 1.0f);
    text_fit(c, tr("Phone transfer"), kRows.x, 198.0f, 40.0f, t.title, kRows.w);
    text_fit(c, std::string(Nightshade::Systems::Describe(phone_transfer_system_).name),
             kRows.x, 244.0f, 28.0f, t.accent_pale, kRows.w);
    qr_code(c, phone_transfer_qr_, {kRows.x, 320.0f, 382.0f, 382.0f});
    constexpr float left = 780.0f, width = 770.0f;
    text_fit(c, tr("Scan the code with your phone, or open the address below."), left, 380.0f, 25.0f, t.copy, width);
    const auto divider = phone_transfer_.url.find('#');
    text_fit(c, phone_transfer_.url.substr(0, divider), left, 443.0f, 29.0f, t.title, width);
    text_fit(c, phone_transfer_.label, left, 508.0f, 24.0f, t.copy, width);
    if (divider != std::string::npos) {
        text_fit(c, phone_transfer_.url.substr(divider + 1, 32), left, 580.0f, 25.0f, t.accent_pale, width);
        text_fit(c, phone_transfer_.url.substr(divider + 33), left, 622.0f, 25.0f, t.accent_pale, width);
    }
    const bool ready = phone_transfer_.receives_save && services_.phone_save_import_ready();
    if (ready) {
        const auto message = phone_save_confirm_ ?
            tr("Press again to replace this game's save. The current one is backed up.") : tr("Ready");
        text_fit(c, message, left, 686.0f, 24.0f, phone_save_confirm_ ? t.warning : t.title, width);
    }
    const Hint hints[] = {{Pad::circle, TR("Close")},
                          {Pad::cross, phone_save_confirm_ ? TR("Confirm") : TR("Import")}};
    draw_menu_hints(c, hints, ready ? 2 : 1, kRows.x, 894.0f, t.copy, kRows.w);
    c.list.pop_opacity();
    return true;
}

void Launcher::draw_game_folders(Canvas& c, float opened) {
    if (draw_phone_transfer(c, opened)) return;
    const auto& t = th();
    const bool browsing = folder_mode_ == FolderMode::browse;
    const bool results = folder_mode_ == FolderMode::results;
    const char* title = results ? tr("Folders found") : browsing ? tr("Find games") : tr("Game folders");
    c.list.push_opacity(opened);
    glass(c, kPanel, t.radius_card, t.panel.with_alpha(0.98f), t.accent.with_alpha(0.5f), 1.0f);
    text_fit(c, title, kRows.x, 198.0f, 40.0f, t.title, kRows.w);
    text_fit(c, std::string(Nightshade::Systems::Describe(folder_system_).name), kRows.x, 244.0f, 28.0f, t.accent_pale, kRows.w);
    if (browsing || results)
        text_fit(c, folder_directory_, kRows.x, 294.0f, 25.0f, t.copy, kRows.w);
    c.list.push_clip(kRows);
    for (int i = folder_rows_.first_row(); i <= folder_rows_.last_row(); ++i) {
        const auto index = static_cast<std::size_t>(i);
        const Rect row{kRows.x, kRows.y + i * kPitch - folder_rows_.scroll(), kRows.w - 24.0f, kPitch - 8.0f};
        const bool selected = folder_rows_.selected == i;
        c.list.rounded_rect(row, 12.0f, selected ? t.row_focus : t.row);
        focus_ring(c, row, 12.0f, selected ? 1.0f : 0.0f);
        const auto text_y = baseline(row.y, row.h, 25.0f);
        const std::string label = results ? folder_results_.folders[index].path :
            browsing ? folder_entries_[index] : i == 0 ? tr("Find games") : managed_folders_[index - 1].path;
        text_fit(c, label, row.x + 18.0f, text_y, 25.0f, t.title, row.w - (results ? 220.0f : 40.0f));
        if (results) {
            const auto count = folder_results_.folders[index].games;
            text_fit(c, fill(count == 1 ? tr("{0} game") : tr("{0} games"), {std::to_string(count)}),
                     row.x + row.w - 190.0f, text_y, 24.0f, t.meta, 172.0f);
        }
    }
    c.list.pop_clip();
    if (folder_rows_.count > folder_rows_.visible) scrollbar(c, folder_rows_, kRows.x + kRows.w - 10.0f, kRows.y, kRows.h);

    std::string notice = folder_notice_;
    if (folder_scan_.valid()) notice = folder_stop_ ? tr("Cancelling...") : tr("Reading...");
    if (notice.empty() && results && folder_results_.limited) notice = tr("Scan limit reached. Results may be incomplete.");
    if (notice.empty() && results && folder_results_.folders.empty()) notice = tr("No ROM files found.");
    text_fit(c, notice, kRows.x, 826.0f, 25.0f, t.copy, kRows.w);
    Hint hints[4];
    int count = 0;
    if (!folder_scan_.valid()) {
        if (folder_rows_.count > 0)
            hints[count++] = {Pad::cross, results ? TR("Add folder") : browsing || folder_rows_.selected == 0 ? TR("Open") : folder_remove_armed_ ? TR("Confirm") : TR("Remove")};
        if (browsing && folder_directory_ != "/") hints[count++] = {Pad::square, TR("Search this folder")};
        if (!browsing && !results && !folder_remove_armed_ && services_.phone_transfer_available())
            hints[count++] = {Pad::triangle, TR("Phone transfer")};
    }
    hints[count++] = {Pad::circle, folder_scan_.valid() ? TR("Cancel") : TR("Back")};
    draw_menu_hints(c, hints, count, kRows.x, 894.0f, t.copy, kRows.w);
    c.list.pop_opacity();
}
} // namespace pe::ui
