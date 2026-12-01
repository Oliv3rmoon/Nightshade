// SPDX-License-Identifier: GPL-3.0-or-later
// Adapted from PlayTendoh's port/app/menu_access.h and port/app/menu_canvas.h
// at 404d32e20a9d418aecf64cfe1038e067ba2bb421.
#pragma once

namespace Nightshade::Systems {
struct PauseMenuAccess {
    bool larger = false, contrast = false, still = false;

    // PlayTendoh's in-game scaling, applied to both layout and drawing.
    constexpr float Grown(float size) const {
        return larger ? size * 1.15f : size;
    }

    constexpr float PanelAlpha(float alpha) const {
        return contrast ? 1.0f : alpha;
    }

    constexpr float FocusWidth() const {
        return contrast ? 4.0f : 0.0f;
    }
};
} // namespace Nightshade::Systems
