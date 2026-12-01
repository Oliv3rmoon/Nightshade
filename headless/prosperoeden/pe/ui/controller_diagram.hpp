// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "pe/gfx/pad_shape.hpp"
#include "../../../button_mapping.h"

namespace pe::ui
{

using gfx::Color;
using gfx::Rect;

struct ControllerPalette
{
    Color background, frame, shell, outline, center, center_outline;
    Color button, active_button, selection, selection_fill;
    float panel_radius, label_weight;
    bool contrast;
};

struct ControllerButton
{
    Pad mark;
    float x, y, size;
};

// Matches the physical input IDs in button_mapping.h.
inline constexpr std::array kControllerButtons{
    ControllerButton{Pad::cross, 349.0f, 221.0f, 30.0f},
    ControllerButton{Pad::circle, 376.0f, 184.0f, 30.0f},
    ControllerButton{Pad::square, 322.0f, 184.0f, 30.0f},
    ControllerButton{Pad::triangle, 349.0f, 147.0f, 30.0f},
    ControllerButton{Pad::l1, 112.0f, 90.0f, 35.0f},
    ControllerButton{Pad::r1, 348.0f, 90.0f, 35.0f},
    ControllerButton{Pad::l2, 112.0f, 47.0f, 33.0f},
    ControllerButton{Pad::r2, 348.0f, 47.0f, 33.0f},
    ControllerButton{Pad::l3, 190.0f, 232.0f, 55.0f},
    ControllerButton{Pad::r3, 270.0f, 232.0f, 55.0f},
    ControllerButton{Pad::options, 286.0f, 150.0f, 22.0f},
    ControllerButton{Pad::create, 174.0f, 150.0f, 22.0f},
    ControllerButton{Pad::touchpad, 230.0f, 156.0f, 46.0f},
};
static_assert(kControllerButtons.size() == Eden::kPadButtons);

inline void draw_controller_diagram(gfx::DrawList &list, const gfx::Font &font, std::uint32_t texture, Rect box,
                                    int active_pad, const ControllerPalette &palette)
{
    list.bordered_rect(box, palette.panel_radius, palette.background,
                       palette.contrast ? 2.0f : 1.0f, palette.frame);
    const float x = box.x;
    const float y = box.y + (box.h - 408.0f) * 0.5f;
    // The two grips and center are first outlined, then filled as one hull.
    const auto hull = [&](float inset, Color color) {
        const float grip = 108.0f - 2.0f * inset;
        list.line(x + 111.0f, y + 201.0f, x + 85.0f, y + 296.0f, grip, color);
        list.line(x + 349.0f, y + 201.0f, x + 375.0f, y + 296.0f, grip, color);
        list.rounded_rect({x + 58.0f + inset, y + 106.0f + inset, 344.0f - 2.0f * inset,
                           158.0f - 2.0f * inset}, 45.0f - inset, color);
    };
    hull(0.0f, palette.outline);
    hull(palette.contrast ? 4.0f : 2.0f, palette.shell);
    list.bordered_rect({x + 157.0f, y + 126.0f, 146.0f, 158.0f}, 28.0f, palette.center,
                       palette.contrast ? 2.0f : 1.0f, palette.center_outline);
    const auto pad = [&](Pad mark, float left, float middle, float size, Color ink, Color name_ink) {
        gfx::DrawPadShape(list, font, texture, mark, left, middle, size, ink.with_alpha(0.75f),
                          ink, ink.with_alpha(0.4f), ink, name_ink, palette.label_weight);
    };
    pad(Pad::dpad, x + 78.0f, y + 183.0f, 76.0f, palette.button, palette.button);

    for (int index = 0; index < Eden::kPadButtons; ++index)
    {
        const auto &button = kControllerButtons[index];
        const float width = gfx::PadWidth(button.mark, button.size);
        const float left = x + button.x - width * 0.5f;
        const float middle = y + button.y;
        if (index == active_pad)
        {
            const float height = button.size + 12.0f;
            list.bordered_rect({left - 6.0f, middle - height * 0.5f, width + 12.0f, height},
                               width == button.size ? height * 0.5f : 11.0f, palette.selection_fill,
                               palette.contrast ? 4.0f : 3.0f, palette.selection);
        }
        const Color ink = index == active_pad ? palette.active_button : palette.button;
        pad(button.mark, left, middle, button.size, ink, palette.contrast ? palette.active_button : ink);
    }
}

} // namespace pe::ui
