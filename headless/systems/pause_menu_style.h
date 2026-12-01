// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "pause_menu_access.h"
#include "pe/gfx/draw_list.hpp"
#include "pe/gfx/font.hpp"

namespace Nightshade::Systems {

inline void DrawPauseShell(pe::gfx::DrawList& list, const pe::gfx::Font& font,
                           std::uint32_t texture, std::string_view title, const PauseMenuAccess& access) {
    using pe::gfx::Color;
    const pe::gfx::Rect panel{400, 155, 1120, 770};
    list.rounded_rect({0, 0, 1920, 1080}, 0, Color::rgb(0x08080e, access.PanelAlpha(.82f)));
    if (access.contrast) list.bordered_rect(panel, 24, Color::rgb(0x0a090e), 2, Color::rgb(0xa9a5af));
    else list.rounded_rect(panel, 24, Color::rgb(0x16151d));
    list.text(font, texture, "NIGHTSHADE", 470, 220, access.Grown(22), Color::rgb(access.contrast ? 0xffffff : 0xef5275));
    const float title_size = access.Grown(32);
    list.text(font, texture, font.fit(title, title_size, 980), 470, 280, title_size, Color::rgb(0xffffff));
}

inline void DrawPauseFocus(pe::gfx::DrawList& list, pe::gfx::Rect rect, float radius,
                            const PauseMenuAccess& access) {
    using pe::gfx::Color;
    if (const auto width = access.FocusWidth(); width > 0)
        list.bordered_rect(rect, radius, Color::rgb(0x301625), width, Color::rgb(0xffffff));
    else list.rounded_rect(rect, radius, Color::rgb(0x542537));
}

} // namespace Nightshade::Systems
