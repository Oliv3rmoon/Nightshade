// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#include "pe/ui/launcher.hpp"
#include <algorithm>
#include <chrono>

namespace pe::ui {
using audio::Cue;
void Launcher::open_cover_art(const Game& game) {
    if (cover_browse_task_.valid() || cover_change_task_.valid()) { say(tr("Finishing the previous cover operation. Try again."), true); return; }
    cover_return_ = modal_; cover_game_ = game;
    cover_entries_ = services_.cover_locations(game);
    cover_row_ = 0; cover_directory_.clear(); cover_preview_.clear(); cover_notice_.clear(); cover_reset_armed_ = false;
    const auto selected = services_.cover_selection(game.file);
    cover_custom_ = selected.custom; cover_notice_ = selected.error;
    modal_ = modal_shown_ = Modal::cover_art;
    popup_.clear(); message_.clear(); cue(Cue::open);
}
void Launcher::browse_cover_art(const std::string& directory) {
    if (cover_browse_task_.valid() || cover_change_task_.valid()) return;
    cover_stop_ = false; cover_directory_ = directory; cover_preview_.clear(); cover_reset_armed_ = false;
    cover_notice_ = tr("Reading folder..."); cover_entries_.clear(); cover_row_ = 0;
    cover_browse_task_ = std::async(std::launch::async, [this, directory] { return services_.cover_folder(directory, cover_stop_); });
}
void Launcher::poll_cover_art() {
    if (cover_browse_task_.valid() && cover_browse_task_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        CoverFolder result;
        try { result = cover_browse_task_.get(); } catch (...) { result.error = tr("The cover folder could not be read."); }
        if (modal_ == Modal::cover_art) {
            cover_entries_ = std::move(result.entries); cover_row_ = 0;
            cover_notice_ = !result.error.empty() ? result.error : result.limited ? tr("Folder limit reached. Use a smaller folder to see all images.") : std::string{};
        }
    }
    if (cover_change_task_.valid() && cover_change_task_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        CoverChange result;
        try { result = cover_change_task_.get(); } catch (...) { result.error = tr("The cover could not be changed. Try again."); }
        cover_reset_armed_ = false;
        if (!result.ok) { cover_notice_ = result.error; cue(Cue::error); return; }
        cover_custom_ = result.custom;
        textures_.invalidate_cover(result.path);
        cover_game_.cover = result.path;
        if (scan_.valid()) cover_changes_[cover_game_.file] = result.path;
        for (auto& game : games_) if (game.file == cover_game_.file) game.cover = result.path;
        name_home_games();
        cover_preview_.clear();
        cover_notice_ = result.custom ? tr("Custom cover saved. The original image was kept.") : tr("Automatic cover restored.");
        cue(Cue::saved);
    }
}
void Launcher::press_cover_art(Key key) {
    if (cover_change_task_.valid()) {
        if (key == Key::circle) { cover_stop_ = true; cover_notice_ = tr("Cancel requested. Waiting for the cover operation to finish..."); }
        return;
    }
    if (key == Key::circle) {
        cover_stop_ = true;
        const auto game = std::find_if(games_.begin(), games_.end(), [&](const auto& value) { return value.file == cover_game_.file; });
        if (game == games_.end()) { close_modal(); return; }
        const int index = static_cast<int>(game - games_.begin());
        if (cover_return_ == Modal::quick) quick_game_ = index;
        if (cover_return_ == Modal::system_game) system_game_ = index;
        modal_ = modal_shown_ = cover_return_; cue(Cue::back); return;
    }
    if (cover_browse_task_.valid()) return;
    if (key == Key::l1) {
        cover_entries_ = services_.cover_locations(cover_game_); cover_directory_.clear(); cover_preview_.clear();
        cover_row_ = 0; cover_notice_.clear(); cover_reset_armed_ = false; cue(Cue::page); return;
    }
    if (key == Key::r1) { if (!cover_directory_.empty()) browse_cover_art(cover_directory_); return; }
    if (key == Key::up || key == Key::down) {
        if (!cover_entries_.empty()) cover_row_ = std::clamp(cover_row_ + (key == Key::down ? 1 : -1), 0, static_cast<int>(cover_entries_.size())-1);
        cover_reset_armed_ = false; cue(Cue::focus); return;
    }
    if (key == Key::cross && !cover_entries_.empty()) {
        const auto entry = cover_entries_[static_cast<std::size_t>(cover_row_)];
        if (entry.directory) browse_cover_art(entry.path);
        else { cover_preview_ = entry.path; textures_.invalidate_cover(entry.path); cover_notice_ = tr("Preview only. Select Use image to save this cover."); cover_reset_armed_ = false; }
        cue(Cue::select); return;
    }
    std::string source;
    if (key == Key::triangle) {
        if (cover_preview_.empty()) { cover_notice_ = tr("Open an image to preview it first."); return; }
        source = cover_preview_;
    } else if (key == Key::square) {
        if (!cover_custom_) { cover_notice_ = tr("This game already uses its automatic cover."); return; }
        if (!cover_reset_armed_) { cover_reset_armed_ = true; cover_notice_ = tr("Select Automatic again to restore the extracted or sidecar cover."); return; }
    } else return;
    cover_stop_ = false; cover_notice_ = source.empty() ? tr("Restoring automatic cover...") : tr("Saving cover...");
    const auto file = cover_game_.file;
    cover_change_task_ = std::async(std::launch::async, [this, file, source] { return services_.change_cover(file, source, cover_stop_); });
}
void Launcher::draw_cover_art(Canvas& c, float opened) {
    const auto& t = th();
    c.list.push_opacity(opened);
    glass(c, {155, 105, 1610, 870}, t.radius_card, t.panel.with_alpha(.98f), t.accent.with_alpha(.5f), 1);
    text(c, tr("COVER ART"), 200, 160, 23, t.accent_pale);
    text_fit(c, cover_game_.name, 200, 207, 34, t.title, 1500);
    text_fit(c, cover_directory_.empty() ? tr("Choose a location") : cover_directory_, 200, 266, 22, t.copy, 920);
    const int count = static_cast<int>(cover_entries_.size());
    const int first = std::clamp(cover_row_-3, 0, std::max(0, count-7));
    for (int i = first; i < std::min(first+7, count); ++i) {
        const auto& entry = cover_entries_[static_cast<std::size_t>(i)];
        const Rect row{200, 298.0f + (i-first)*68, 890, 60};
        c.list.rounded_rect(row, 10, i == cover_row_ ? t.row_focus : t.panel);
        focus_ring(c, row, 10, i == cover_row_ ? 1 : 0);
        text_fit(c, entry.name, 222, row.y+39, 25, t.title, 730);
        text(c, entry.directory ? tr("OPEN") : tr("IMAGE"), 1064, row.y+37, 17, t.meta, Align::right);
    }
    if (!count && !cover_browse_task_.valid()) text(c, tr("No folders or supported images here."), 222, 350, 25, t.copy);
    text(c, cover_preview_.empty() ? (cover_custom_ ? tr("CURRENT CUSTOM COVER") : tr("CURRENT AUTOMATIC COVER")) : tr("IMAGE PREVIEW"), 1190, 267, 20, t.accent_pale);
    const std::string path = cover_preview_.empty() ? cover_game_.cover : cover_preview_;
    const Rect picture{1190, 298, 500, 500};
    c.list.rounded_rect(picture, 16, t.row);
    const auto art = c.textures.cover(path, 500);
    if (art.texture && art.width && art.height) {
        const float scale = std::min(500.0f/art.width, 500.0f/art.height);
        const float w = art.width*scale, h = art.height*scale;
        constexpr Color untinted{1, 1, 1, 1};
        c.list.image(art.texture, {picture.x+(500-w)/2, picture.y+(500-h)/2, w, h}, {0,0,1,1}, untinted);
    } else if (art.missing) text_fit(c, path.empty() ? tr("No cover yet") : tr("Image could not be opened"), 1220, 550, 25, t.copy, 440);
    text_fit(c, tr("PNG / JPEG / TGA - fits without stretching"), 1190, 830, 19, t.meta, 500);
    const auto notice = cover_notice_.empty() ? tr("Open an image, check its preview, then select Use image. Maximum 16 MiB / 16 megapixels.") : cover_notice_;
    notice_block(c, notice, 200, 828, 23, 29, t.copy, 890, 3, false);
    static constexpr Hint hints[] = {{Pad::cross, TR("Open / preview")}, {Pad::triangle, TR("Use image")},
        {Pad::square, TR("Automatic")}, {Pad::circle, TR("Back / cancel")}, {Pad::l1, TR("Locations")}, {Pad::r1, TR("Refresh")}};
    draw_menu_hints(c, hints, 6, 200, 940, t.copy, 1500);
    c.list.pop_opacity();
}
}
