// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#include "pe/ui/compatibility_prompt.hpp"
#include "../../../compatibility_submit.h"

#include <chrono>

namespace pe::ui {
namespace {
using Nightshade::Compatibility::Outcome;
constexpr std::array outcomes{Outcome::played, Outcome::issues, Outcome::could_not_play};
constexpr const char* labels[] = {TR("Played"), TR("Played with issues"), TR("Could not play")};
constexpr gfx::Rect kPanel{230, 86, 1460, 908};
}

CompatibilityPrompt::CompatibilityPrompt(std::optional<Nightshade::Compatibility::Draft> report,
                                         std::string_view release, std::string directory, MenuBinding menu,
                                         Sender sender, std::string destination)
    : report_(report), release_(release), directory_(std::move(directory)),
      sender_(std::move(sender)), destination_(std::move(destination)), menu_(menu) {
    if (report_) preview_ = Nightshade::Compatibility::Encode(*report_, release_, outcome_);
}

CompatibilityPrompt::~CompatibilityPrompt() {
    transfer_stop_ = true;
}

void CompatibilityPrompt::Tick() {
    if (!transfer_.valid() || transfer_.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
        return;
    const bool sent = transfer_.get();
    status_ = sent ? Status::sent : Status::send_failed;
    if (!sent && transfer_stop_) preview_.clear();
}

void CompatibilityPrompt::Press(Key key) {
    if (!Open()) return;
    key = menu_key_for(key, menu_);
    if (status_ == Status::sending) {
        if (key == Key::circle) transfer_stop_ = true;
        return;
    }
    const bool complete = status_ == Status::exported || status_ == Status::sent;
    if (key == Key::circle || (key == Key::cross && (row_ == Row::not_now || complete))) {
        preview_.clear();
        return;
    }
    if (complete) return;
    if (key == Key::up || key == Key::down) {
        const int last = sender_ ? static_cast<int>(Row::send) : static_cast<int>(Row::export_report);
        row_ = static_cast<Row>(std::clamp(static_cast<int>(row_) + (key == Key::down ? 1 : -1), 0, last));
        return;
    }
    if (row_ == Row::outcome && (key == Key::left || key == Key::right || key == Key::cross)) {
        const int count = static_cast<int>(outcomes.size());
        const int next = outcome_ ? (static_cast<int>(*outcome_) + (key == Key::left ? count - 1 : 1)) % count :
            key == Key::left ? count - 1 : 0;
        outcome_ = outcomes[static_cast<std::size_t>(next)];
        preview_ = Nightshade::Compatibility::Encode(*report_, release_, outcome_);
        receipt_.clear();
        status_ = Status::preview;
        return;
    }
    if ((row_ != Row::export_report && row_ != Row::send) || key != Key::cross) return;
    if (!outcome_) {
        status_ = Status::choose_outcome;
        row_ = Row::outcome;
        return;
    }
    if (row_ == Row::export_report) {
        status_ = Nightshade::Compatibility::Export(directory_, *report_, release_, *outcome_) ?
            Status::exported : Status::failed;
        return;
    }
    try {
        if (receipt_.empty()) receipt_ = Nightshade::Compatibility::NewReceipt();
        if (receipt_.empty()) {
            status_ = Status::send_failed;
            return;
        }
        transfer_stop_ = false;
        transfer_ = std::async(std::launch::async, [send = sender_, body = preview_, receipt = receipt_, stop = &transfer_stop_] {
            try {
                return send(body, receipt, *stop);
            } catch (...) {
                return false;
            }
        });
        status_ = Status::sending;
    } catch (...) {
        status_ = Status::send_failed;
    }
}

void CompatibilityPrompt::Draw(gfx::DrawList& list, const Fonts& fonts) const {
    if (!Open() || !fonts.font) return;
    const auto& theme = th();
    list.rounded_rect({0, 0, 1920, 1080}, 0, theme.scrim.with_alpha(.88f));
    list.bordered_rect(kPanel, theme.radius_card, theme.panel, 2, theme.accent.with_alpha(.7f));
    const auto text = [&](std::string_view line, float x, float y, float nominal, gfx::Color color, float width) {
        float size = text_size(nominal);
        const float measured = fonts.font->measure(line, size);
        if (measured > width) size *= width / measured;
        list.text(*fonts.font, fonts.texture, line, x, y, size, look().high_contrast ? gfx::Color::rgb(0xffffff) : color);
    };
    const float left = kPanel.x + 48, width = kPanel.w - 96;
    text(tr("Compatibility report"), left, 171, 44, theme.title, width);
    const bool exported = status_ == Status::exported;
    const bool sent = status_ == Status::sent;
    const auto subtitle = exported ? tr("Saved on this console.") :
        sender_ ? std::string_view(destination_) : tr("Review your report before exporting it.");
    text(subtitle, left, 222, 27, theme.copy, width);
    if (exported) {
        text(directory_ + "/" + Nightshade::Compatibility::kExportName, left, 292, 25, theme.title, width);
    } else if (!sent) {
        list.rounded_rect({left, 253, width, 351}, 16, theme.base);
        std::string_view remaining = preview_;
        float baseline = 287;
        while (!remaining.empty()) {
            const auto end = remaining.find('\n');
            const auto line = remaining.substr(0, end);
            text(line, left + 25, baseline, 24, theme.title, width - 50);
            remaining.remove_prefix(line.size() + (end != remaining.npos));
            baseline += 35;
        }
    }
    const auto row = [&](int place, std::string_view label, bool focused) {
        const gfx::Rect bounds{left, 629.0f + place * 70, width, 60};
        list.bordered_rect(bounds, 14, focused ? theme.row_focus : theme.row,
            focused ? 2.0f : 0.0f, theme.accent_pale);
        text(label, bounds.x + 24, baseline(bounds.y, bounds.h, 29), 29, theme.title, bounds.w - 48);
    };
    if (exported || sent) { row(0, tr("Done"), true); return; }
    row(0, tr("Not now"), row_ == Row::not_now);
    const auto outcome = outcome_ ? tr(labels[static_cast<std::size_t>(*outcome_)]) : tr("Choose a result");
    row(1, std::string("‹  ") + outcome + "  ›", row_ == Row::outcome);
    row(2, tr("Export JSON"), row_ == Row::export_report);
    if (sender_) row(3, tr("Send to public log"), row_ == Row::send);
    if (status_ == Status::sending)
        text(tr("Connecting..."), left, 938, 24, theme.copy, width);
    if (status_ == Status::send_failed)
        text(tr("Connection failed"), left, 938, 24, theme.warning, width);
    if (status_ == Status::failed)
        text(tr("Could not save. Please try again."), left, 938, 24, theme.warning, width);
    if (status_ == Status::choose_outcome)
        text(tr("Choose a result"), left, 938, 24, theme.warning, width);
}

} // namespace pe::ui
