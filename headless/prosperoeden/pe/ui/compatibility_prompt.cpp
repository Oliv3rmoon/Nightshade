// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#include "pe/ui/compatibility_prompt.hpp"

namespace pe::ui {
namespace {
using Nightshade::Compatibility::Outcome;
constexpr std::array outcomes{Outcome::played, Outcome::issues, Outcome::could_not_play};
constexpr const char* labels[] = {TR("Played"), TR("Played with issues"), TR("Could not play")};
constexpr gfx::Rect kPanel{230, 86, 1460, 908};
}

CompatibilityPrompt::CompatibilityPrompt(std::optional<Nightshade::Compatibility::Draft> report,
                                         std::string_view release, std::string directory, MenuBinding menu)
    : report_(report), release_(release), directory_(std::move(directory)), menu_(menu) {
    if (report_) preview_ = Nightshade::Compatibility::Encode(*report_, release_, outcome_);
}

void CompatibilityPrompt::Press(Key key) {
    if (!Open()) return;
    key = menu_key_for(key, menu_);
    if (key == Key::circle || (key == Key::cross && (row_ == Row::not_now || status_ == Status::exported))) {
        preview_.clear();
        return;
    }
    if (status_ == Status::exported) return;
    if (key == Key::up || key == Key::down) {
        row_ = static_cast<Row>(std::clamp(static_cast<int>(row_) + (key == Key::down ? 1 : -1), 0, 2));
        return;
    }
    if (row_ == Row::outcome && (key == Key::left || key == Key::right || key == Key::cross)) {
        const int count = static_cast<int>(outcomes.size());
        const int next = outcome_ ? (static_cast<int>(*outcome_) + (key == Key::left ? count - 1 : 1)) % count :
            key == Key::left ? count - 1 : 0;
        outcome_ = outcomes[static_cast<std::size_t>(next)];
        preview_ = Nightshade::Compatibility::Encode(*report_, release_, outcome_);
        status_ = Status::preview;
    } else if (row_ == Row::export_report && key == Key::cross) {
        if (!outcome_) { status_ = Status::choose_outcome; row_ = Row::outcome; }
        else status_ = Nightshade::Compatibility::Export(directory_, *report_, release_, *outcome_) ?
            Status::exported : Status::failed;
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
    text(exported ? tr("Saved on this console.") : tr("Review your report before exporting it."),
         left, 222, 27, theme.copy, width);
    if (exported) {
        text(directory_ + "/" + Nightshade::Compatibility::kExportName, left, 292, 25, theme.title, width);
    } else {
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
        const gfx::Rect bounds{left, 629.0f + place * 81, width, 68};
        list.bordered_rect(bounds, 14, focused ? theme.row_focus : theme.row,
            focused ? 2.0f : 0.0f, theme.accent_pale);
        text(label, bounds.x + 24, baseline(bounds.y, bounds.h, 29), 29, theme.title, bounds.w - 48);
    };
    if (exported) { row(0, tr("Done"), true); return; }
    row(0, tr("Not now"), row_ == Row::not_now);
    const auto outcome = outcome_ ? tr(labels[static_cast<std::size_t>(*outcome_)]) : tr("Choose a result");
    row(1, std::string("‹  ") + outcome + "  ›", row_ == Row::outcome);
    row(2, tr("Export JSON"), row_ == Row::export_report);
    if (status_ == Status::failed)
        text(tr("Could not save. Please try again."), left, 928, 24, theme.warning, width);
    if (status_ == Status::choose_outcome)
        text(tr("Choose a result"), left, 928, 24, theme.warning, width);
}

} // namespace pe::ui
