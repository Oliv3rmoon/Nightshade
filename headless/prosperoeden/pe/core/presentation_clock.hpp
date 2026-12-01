// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <algorithm>
#include <cmath>

namespace pe::tween {

// EGL's vertical sync paces the loop. Use the configured display period to smooth
// small timestamp variations while keeping missed refreshes in the elapsed time.
// Input, polling and other work keep their original, unsmoothed frame time.
class PresentationClock {
public:
    explicit PresentationClock(int refresh_hz = 0) { reset(refresh_hz); }

    void reset(int refresh_hz) {
        period_ = refresh_hz > 0 ? 1.0f / static_cast<float>(refresh_hz) : 0.0f;
        remainder_ = 0.0f;
    }

    float step(float elapsed) {
        if (elapsed <= 0.0f || !std::isfinite(elapsed)) return 0.0f;
        constexpr float max_step = 0.05f;
        if (elapsed > max_step) {
            remainder_ = 0.0f;
            return max_step;
        }
        float motion = elapsed + remainder_;
        if (period_ > 0.0f) {
            const float expected = period_ * std::round(elapsed / period_);
            if (expected >= period_ && std::abs(elapsed - expected) <= period_ * 0.20f)
                motion = expected + (motion - expected) * 0.25f;
        }
        // A frame outside the smoothing window pays back the remaining correction.
        motion = std::clamp(motion, 0.0f, max_step);
        remainder_ += elapsed - motion;
        return motion;
    }

private:
    float period_ = 0.0f;
    float remainder_ = 0.0f;
};

} // namespace pe::tween
