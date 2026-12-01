// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <algorithm>
#include <cmath>
#include <limits>
#include <span>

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

// Expand the current row while the previous row collapses. The exponential
// step keeps the motion consistent when the display takes longer to present.
struct PauseHelpMotion {
    static constexpr unsigned none = std::numeric_limits<unsigned>::max();
    unsigned current = none, previous = none;
    float current_mix = 0, previous_mix = 0;

    void Step(unsigned selection, float seconds, bool still) {
        if (current == none) {
            current = selection;
            current_mix = 1.0f;
        } else if (selection != current) {
            const float next_mix = selection == previous ? previous_mix : 0.0f;
            previous = current;
            previous_mix = current_mix;
            current = selection;
            current_mix = next_mix;
        }
        const float glide = still ? 1.0f : 1.0f - std::exp(-14.0f * seconds);
        current_mix += (1.0f - current_mix) * glide;
        previous_mix -= previous_mix * glide;
    }

    float Mix(unsigned row) const {
        return row == current ? current_mix : row == previous ? previous_mix : 0.0f;
    }
};

struct PauseListPosition { float scroll = 0, height = 0; };

inline PauseListPosition KeepPauseRowVisible(std::span<const float> rows, unsigned selected,
                                             float room, float scroll) {
    float height = 0, before = 0;
    for (std::size_t i = 0; i < rows.size(); ++i) {
        if (i == selected) before = height;
        height += rows[i];
    }
    if (selected < rows.size()) {
        if (scroll > before) scroll = before;
        else if (before + rows[selected] > scroll + room)
            scroll = std::min(before, before + rows[selected] - room);
    }
    return {std::clamp(scroll, 0.0f, std::max(0.0f, height - room)), height};
}
} // namespace Nightshade::Systems
