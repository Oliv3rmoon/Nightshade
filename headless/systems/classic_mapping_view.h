// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "pause_menu_style.h"
#include "presentation.h"
#include "pe/ui/controller_diagram.hpp"

namespace Nightshade::Systems {

inline void DrawClassicMappingView(pe::gfx::DrawList& list, const pe::gfx::Font& font, std::uint32_t texture,
                                   const PauseMenuAccess& access, std::string_view name,
                                   const Eden::ButtonMapping& mapping, unsigned selected,
                                   std::string_view reset, std::string_view back, std::string_view feedback) {
    using pe::gfx::Color;
    constexpr const char* game_buttons[]{"A", "B", "X", "Y", "L", "R", "ZL", "ZR", "Plus", "Minus",
                                         "Left stick press", "Right stick press"};
    static_assert(std::size(game_buttons) == Eden::kGameButtons);
    const auto text = [&](std::string_view label, float x, float y, float size, unsigned color, float width) {
        const float grown = access.Grown(size);
        list.text(font, texture, font.fit(label, grown, width), x, y, grown,
                  Color::rgb(access.contrast ? 0xffffff : color));
    };

    constexpr pe::gfx::Rect panel{300, 95, 1320, 900};
    list.rounded_rect({0, 0, 1920, 1080}, 0, Color::rgb(0x08080e, access.PanelAlpha(.88f)));
    if (access.contrast) list.bordered_rect(panel, 24, Color::rgb(0x0a090e), 2, Color::rgb(0xa9a5af));
    else list.rounded_rect(panel, 24, Color::rgb(0x16151d));
    text("Button mapping", 360, 166, 32, 0xffffff, 1190);
    text(name, 360, 220, 28, 0xffffff, 1190);
    text("Player 1 in this game. Changes apply when you resume.", 360, 258, 22, 0xc9c3d1, 1190);

    constexpr unsigned visible = 6;
    const auto first = selected < 3 ? 0u : std::min(selected - 3, unsigned{Eden::kGameButtons} - visible);
    for (unsigned row = first; row < first + visible; ++row) {
        const float y = 289 + (row - first) * 68;
        if (row == selected) DrawPauseFocus(list, {350, y, 696, 60}, 10, access);
        text(game_buttons[row], 375, y + 39, 25, 0xffffff, 370);
        text(Retro::PadButtonName(mapping[row]), 772, y + 39, 24, 0xa4e1c8, 252);
    }
    const auto outline = Color::rgb(access.contrast ? 0xffffff : 0xbdb6c5);
    pe::ui::draw_controller_diagram(list, font, texture, {1080, 289, 460, 400}, mapping[selected],
        {Color::rgb(0x0a090e), Color::rgb(access.contrast ? 0xffffff : 0x45404e),
         Color::rgb(access.contrast ? 0x0a090e : 0x38202e), outline,
         Color::rgb(0x16151d), outline.with_alpha(access.contrast ? 1.0f : .58f),
         Color::rgb(access.contrast ? 0xffffff : 0xc9c3d1), Color::rgb(0xffffff),
         Color::rgb(access.contrast ? 0xffffff : 0xef5275), Color::rgb(0xef5275, .28f),
         18, .8f, access.contrast});

    text("Left or Right to change", 360, 782, 22, 0xc9c3d1, 290);
    text(std::string(reset) + " restores profile defaults", 670, 782, 22, 0xc9c3d1, 600);
    text(std::string(back) + " goes back", 1310, 782, 22, 0xc9c3d1, 230);
    if (!feedback.empty()) {
        const auto lines = font.wrap(feedback, access.Grown(20), 1190);
        for (std::size_t line = 0; line < std::min<std::size_t>(3, lines.size()); ++line)
            text(lines[line], 360, 845 + line * access.Grown(25), 20, 0xffb46c, 1190);
    }
}

} // namespace Nightshade::Systems
