// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace Nightshade::Systems {
struct PauseMenuAccess {
    bool larger = false, contrast = false, still = false;

    // Apply the same scale to layout and drawing.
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
