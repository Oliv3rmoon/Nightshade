// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#include "pe/ui/launcher.hpp"
#include "pe/core/log.hpp"
#include <algorithm>
#include <chrono>

namespace pe::ui {
using audio::Cue;
using Nightshade::Collections::Result;
namespace {
constexpr Rect kPanel{414.0f, 130.0f, 1092.0f, 820.0f};
constexpr float kTop = 278.0f, kPitch = 72.0f, kRowHeight = 64.0f;

bool Contains(const Nightshade::Collections::Group& group, const std::string& file) {
    return std::find(group.games.begin(), group.games.end(), file) != group.games.end();
}
}

void Launcher::open_collections(const std::string& game) {
    collection_from_ = modal_;
    collection_game_ = game;
    collections_ = services_.collections();
    collection_rows_.visible = 7;
    collection_rows_.pitch = kPitch;
    collection_rows_.wrap = false;
    int focus = 0;
    if (game.empty() && collections_) {
        for (int i = 0; i < static_cast<int>(collections_->size()); ++i)
            if ((*collections_)[static_cast<std::size_t>(i)].name == library_collection_) focus = i + 1;
    }
    collection_rows_.reset(collection_row_count(), focus);
    open_modal(Modal::collections);
}

int Launcher::collection_row_count() const {
    return collections_ ? static_cast<int>(collections_->size()) + (collection_game_.empty() ? 2 : 1) : 0;
}

bool Launcher::collection_game_available() const {
    return collection_game_.empty() || std::any_of(games_.begin(), games_.end(), [&](const auto& item) {
        return !item.remote && item.file == collection_game_;
    });
}

bool Launcher::collection_saved(Result result) {
    switch (result) {
    case Result::saved:
        message_.clear();
        collections_ = services_.collections();
        filter_library();
        cue(Cue::saved);
        return true;
    case Result::invalid_name: say(tr("Enter a collection name."), true); break;
    case Result::duplicate: say(tr("You already have a collection with that name."), true); break;
    case Result::limit: say(tr("Collection limit reached."), true); break;
    case Result::unavailable: say(tr("Could not save. Please try again."), true); break;
    }
    cue(Cue::error);
    return false;
}

void Launcher::press_collections(Key key) {
    if (collection_edit_.valid()) return;
    if (key == Key::circle) {
        if (collection_from_ == Modal::none) close_modal();
        else { modal_ = modal_shown_ = collection_from_; message_.clear(); cue(Cue::back); }
        return;
    }
    if (!collections_) return;
    if (key == Key::up || key == Key::down) {
        if (collection_rows_.move(key == Key::down ? 1 : -1)) { message_.clear(); cue(Cue::focus); }
        return;
    }
    if (key != Key::cross) return;
    const bool browse = collection_game_.empty();
    const int row = collection_rows_.selected;
    if (row == collection_row_count() - 1) {
        collection_edit_stop_ = false;
        try {
            collection_edit_ = std::async(std::launch::async, [this] { return services_.ask_collection_name(collection_edit_stop_); });
            cue(Cue::open);
        } catch (const std::exception&) {
            say(tr("The keyboard could not be opened."), true);
            cue(Cue::error);
        }
        return;
    }
    if (browse) {
        library_collection_ = row == 0 ? std::string{} : (*collections_)[static_cast<std::size_t>(row - 1)].name;
        library_filter_ = library_system_ = 0;
        library_search_.clear();
        filter_library();
        if (!library_view_.empty()) library_header_ = -1;
        close_modal();
        return;
    }
    if (!collection_game_available()) {
        (void)collection_saved(Result::unavailable);
        return;
    }
    const auto& group = (*collections_)[static_cast<std::size_t>(row)];
    const bool included = !Contains(group, collection_game_);
    if (collection_saved(services_.set_collection_membership(group.name, collection_game_, included)))
        collection_rows_.reset(collection_row_count(), row);
}

void Launcher::poll_collection_name() {
    if (!collection_edit_.valid() || collection_edit_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
    try {
        const auto name = collection_edit_.get();
        if (!name || modal_ != Modal::collections) return;
        const auto first = name->find_first_not_of(' '), last = name->find_last_not_of(' ');
        const auto clean = first == std::string::npos ? std::string{} : name->substr(first, last - first + 1);
        const int row = collection_rows_.selected;
        const auto result = collection_game_available() ? services_.create_collection(clean, collection_game_) : Result::unavailable;
        if (collection_saved(result)) collection_rows_.reset(collection_row_count(), row);
    } catch (const std::exception& error) {
        sys::log("collection keyboard: %s", error.what());
        say(tr("The keyboard could not be opened."), true);
        cue(Cue::error);
    }
}

void Launcher::draw_collections(Canvas& c, float opened) {
    const Theme& t = th();
    const bool browse = collection_game_.empty();
    c.list.push_opacity(opened);
    glass(c, kPanel, t.radius_card, t.panel.with_alpha(0.98f), t.accent.with_alpha(0.5f), 1.0f);
    text_fit(c, tr("Collections"), kPanel.x + 40.0f, 204.0f, 42.0f,
             t.title, kPanel.w - 80.0f);
    if (!browse) {
        const auto game = std::find_if(games_.begin(), games_.end(), [&](const auto& item) { return item.file == collection_game_; });
        if (game != games_.end())
            text_fit(c, game->name, kPanel.x + 40.0f, 248.0f, 25.0f, t.meta, kPanel.w - 80.0f);
    }
    if (collections_) {
        const int count = collection_row_count();
        c.list.push_clip({kPanel.x + 28.0f, kTop, kPanel.w - 56.0f, kPitch * 7});
        for (int row = collection_rows_.first_row(); row <= collection_rows_.last_row() && row < count; ++row) {
            const float y = kTop + row * kPitch - collection_rows_.scroll();
            const Rect r{kPanel.x + 40.0f, y, kPanel.w - 80.0f, kRowHeight};
            const bool focused = row == collection_rows_.selected;
            const auto* group = row != count - 1 && (!browse || row > 0) ?
                &(*collections_)[static_cast<std::size_t>(row - (browse ? 1 : 0))] : nullptr;
            const std::string_view label = group ? std::string_view(group->name) :
                row == count - 1 ? tr("New collection") : tr("All");
            c.list.rounded_rect(r, 14.0f, focused ? t.row_focus : t.panel);
            focus_ring(c, r, 14.0f, focused ? 1.0f : 0.0f);
            text_fit(c, label, r.x + 20.0f, baseline(r.y, r.h, 30.0f), 30.0f, t.title, r.w - 245.0f);
            if (!browse && group) {
                const bool member = Contains(*group, collection_game_);
                text_fit(c, member ? tr("Remove") : tr("Add"), r.x + r.w - 20.0f, baseline(r.y, r.h, 24.0f),
                         24.0f, member ? t.accent_pale : t.meta, 205.0f, Align::right);
            }
        }
        c.list.pop_clip();
        scrollbar(c, collection_rows_, kPanel.x + kPanel.w - 20.0f, kTop, kPitch * 7);
    }
    const std::string_view status = !collections_ ? tr("Collections could not be read.") :
        collection_edit_.valid() ? tr("Enter a collection name.") : std::string_view(message_);
    if (!status.empty())
        text_fit(c, status, kPanel.x + 40.0f, 836.0f, 26.0f, t.copy, kPanel.w - 80.0f);
    static constexpr Hint hints[] = {{Pad::cross, TR("Select")}, {Pad::circle, TR("Back")}};
    draw_menu_hints(c, hints, 2, kPanel.x + 40.0f, 910.0f, t.copy, kPanel.w - 80.0f);
    c.list.pop_opacity();
}

} // namespace pe::ui
