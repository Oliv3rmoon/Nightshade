// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <span>

namespace Nightshade::Systems {
// Signals originate on the emulation thread, never on the audio-device consumer.
// These drive decorative motion, not a CPU utilization or speed estimate.
struct CoreActivity {
    std::uint64_t frames = 0;
    float audio_level = 0;
    void Frame() { ++frames; audio_level *= .9f; }
    void Audio(std::span<const std::int16_t> samples) {
        float peak = 0;
        for (std::size_t i = 0; i < samples.size(); i += 8)
            peak = std::max(peak, std::abs(static_cast<float>(samples[i])) / 32768.0f);
        audio_level = std::max(audio_level, peak);
    }
    float Phase(bool running, bool reduced_motion) const {
        return running && !reduced_motion ? static_cast<float>(frames % 240) / 240.0f : 0;
    }
    float Glow(bool running, bool reduced_motion) const {
        return running && !reduced_motion ? .18f + .3f * audio_level : .18f;
    }
};
}
