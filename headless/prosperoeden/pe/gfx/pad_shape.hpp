// Copyright (C) 2026 BlackBearReloaded
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "pe/gfx/draw_list.hpp"
#include <algorithm>

namespace pe::ui
{

enum class Pad : std::uint8_t
{
    none,
    cross,
    circle,
    square,
    triangle,
    dpad,
    updown,
    leftright,
    l1,
    r1,
    l2,
    r2,
    l3,
    r3,
    options,
    create,
    touchpad,
};

} // namespace pe::ui

namespace pe::gfx
{

using ui::Pad;

inline float PadWidth(Pad button, float size)
{
    switch (button)
    {
    case Pad::none:
        return 0.0f;
    case Pad::l1:
    case Pad::r1:
    case Pad::l2:
    case Pad::r2:
        return size * 1.45f;
    case Pad::options:
    case Pad::create:
        return size * 1.15f;
    case Pad::touchpad:
        return size * 1.75f;
    default:
        return size;
    }
}

// `light` colors the bars on either side of the touchpad.
inline void DrawPadShape(DrawList &list, const Font &font, std::uint32_t texture,
                         Pad button, float x, float cy, float size,
               Color ring, Color ink, Color dim, Color light, Color name_ink, float name_weight)
{
    const float width = PadWidth(button, size);
    const float cx = x + width * 0.5f;
    const float half = size * 0.5f;
    const float stroke = size * 0.085f;
    switch (button)
    {
    case Pad::none:
        return;
    case Pad::cross:
    {
        const float d = size * 0.17f;
        list.ring(cx, cy, half - 0.5f, 1.6f, ring);
        list.line(cx - d, cy - d, cx + d, cy + d, stroke, ink);
        list.line(cx - d, cy + d, cx + d, cy - d, stroke, ink);
        return;
    }
    case Pad::circle:
        list.ring(cx, cy, half - 0.5f, 1.6f, ring);
        list.ring(cx, cy, size * 0.21f, stroke, ink);
        return;
    case Pad::square:
    {
        const float side = size * 0.36f;
        list.ring(cx, cy, half - 0.5f, 1.6f, ring);
        list.bordered_rect({cx - side * 0.5f, cy - side * 0.5f, side, side}, 1.5f,
                             ink.with_alpha(0.0f), stroke, ink);
        return;
    }
    case Pad::triangle:
    {
        const float w = size * 0.46f;
        const float h = size * 0.40f;
        list.ring(cx, cy, half - 0.5f, 1.6f, ring);
        list.triangle({cx - w * 0.5f, cy - h * 0.60f, w, h}, ink, stroke);
        return;
    }
    case Pad::dpad:
    case Pad::updown:
    case Pad::leftright:
    {
        const float arm = size * 0.36f;
        const float thick = size * 0.26f;
        const Color vertical = button == Pad::leftright ? dim : ink;
        const Color horizontal = button == Pad::updown ? dim : ink;
        list.rounded_rect({cx - arm, cy - thick * 0.5f, arm * 2.0f, thick}, thick * 0.28f,
                            horizontal);
        list.rounded_rect({cx - thick * 0.5f, cy - arm, thick, arm * 2.0f}, thick * 0.28f,
                            vertical);
        if (button != Pad::dpad)
        {
            // Redraw the bright arm over the crossing so it reads as one piece.
            if (button == Pad::updown)
                list.rounded_rect({cx - thick * 0.5f, cy - arm, thick, arm * 2.0f},
                                    thick * 0.28f, ink);
            else
                list.rounded_rect({cx - arm, cy - thick * 0.5f, arm * 2.0f, thick},
                                    thick * 0.28f, ink);
        }
        return;
    }
    case Pad::l1:
    case Pad::r1:
    case Pad::l2:
    case Pad::r2:
    {
        // A shoulder button as a key cap: the bumpers low and wide, the triggers taller and rounder.
        const bool trigger = button == Pad::l2 || button == Pad::r2;
        const float height = size * (trigger ? 0.94f : 0.78f);
        const Rect cap{x, cy - height * 0.5f, width, height};
        const float radius = height * (trigger ? 0.44f : 0.32f);
        list.gradient_rect(cap, radius, ink.with_alpha(0.26f), ink.with_alpha(0.07f));
        list.bordered_rect(cap, radius, ink.with_alpha(0.0f), 1.6f, ring);
        // Light along its upper edge.
        list.line(cap.x + radius, cap.y + 3.0f, cap.x + cap.w - radius, cap.y + 3.0f, 1.0f, ink.with_alpha(0.38f));
        const char *name = button == Pad::l1 ? "L1" : button == Pad::r1 ? "R1" : button == Pad::l2 ? "L2" : "R2";
        const float label_size = size * 0.46f;
        list.text(font, texture, name, cx, cy + size * 0.165f,
                  {label_size, name_ink, Align::center, 0.0f, name_weight * label_size / 48.0f});
        return;
    }
    case Pad::l3:
    case Pad::r3:
    {
        // A stick from above, pressed in: its well, its cap, its name.
        list.ring(cx, cy, half - 0.5f, 1.6f, ring);
        list.circle(cx, cy, size * 0.36f, ink.with_alpha(0.20f));
        list.ring(cx, cy, size * 0.36f, 1.2f, ink.with_alpha(0.55f));
        const float label_size = size * 0.36f;
        list.text(font, texture, button == Pad::l3 ? "L3" : "R3", cx, cy + size * 0.125f,
                  {label_size, name_ink, Align::center, 0.0f, name_weight * label_size / 48.0f});
        return;
    }
    case Pad::options:
    case Pad::create:
    {
        // The two small buttons beside the touchpad: a capsule with its sign.
        const float height = size * 0.62f;
        const Rect cap{x, cy - height * 0.5f, width, height};
        list.gradient_rect(cap, height * 0.5f, ink.with_alpha(0.24f), ink.with_alpha(0.07f));
        list.bordered_rect(cap, height * 0.5f, ink.with_alpha(0.0f), 1.6f, ring);
        if (button == Pad::options)
        {
            // Three lines.
            for (int row = -1; row <= 1; ++row)
                list.line(cx - size * 0.20f, cy + static_cast<float>(row) * size * 0.13f, cx + size * 0.20f,
                            cy + static_cast<float>(row) * size * 0.13f, stroke * 0.8f, ink);
        }
        else
        {
            // Three rays from a point.
            const float foot = cy + size * 0.17f;
            list.line(cx, foot, cx, cy - size * 0.19f, stroke * 0.8f, ink);
            list.line(cx - size * 0.08f, foot, cx - size * 0.24f, cy - size * 0.10f, stroke * 0.8f, ink);
            list.line(cx + size * 0.08f, foot, cx + size * 0.24f, cy - size * 0.10f, stroke * 0.8f, ink);
        }
        return;
    }
    case Pad::touchpad:
    {
        // The touchpad: a wide plate with the light bar at either side of it.
        const float height = size * 0.86f;
        const Rect plate{x + size * 0.14f, cy - height * 0.5f, width - size * 0.28f, height};
        const float radius = height * 0.28f;
        list.gradient_rect(plate, radius, ink.with_alpha(0.26f), ink.with_alpha(0.06f));
        list.bordered_rect(plate, radius, ink.with_alpha(0.0f), 1.6f, ring);
        list.line(plate.x + radius, plate.y + 3.0f, plate.x + plate.w - radius, plate.y + 3.0f, 1.0f,
                    ink.with_alpha(0.38f));
        for (const float side : {x + size * 0.05f, x + width - size * 0.05f})
            list.line(side, cy - height * 0.24f, side, cy + height * 0.24f, std::max(2.0f, size * 0.07f), light);
        return;
    }
    }
}


} // namespace pe::gfx
