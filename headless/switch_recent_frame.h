// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "recent_frames.h"

#include <array>
#include <memory>
#include <mutex>

namespace Eden {

// The renderer only stages small thumbnails. The session owner encodes and saves a
// frame after successful teardown, and callbacks can safely finish after teardown.
class SwitchRecentFrame {
public:
    using Clock = std::chrono::steady_clock;
    using Pixels = std::array<std::uint8_t, Nightshade::RecentFrames::kWidth * Nightshade::RecentFrames::kHeight * 4>;

    bool Due(Clock::time_point now) {
        if (next_capture_ == Clock::time_point::min()) next_capture_ = now + std::chrono::seconds(3);
        return now >= next_capture_;
    }

    std::uint64_t Begin(Clock::time_point now) {
        next_capture_ = now + std::chrono::seconds(30);
        return ++sequence_;
    }

    void Complete(std::uint64_t sequence, std::shared_ptr<const Pixels> pixels, bool flip) {
        std::lock_guard lock(mutex_);
        if (sequence > completed_.sequence) completed_ = {sequence, std::move(pixels), flip};
    }

    std::vector<std::uint8_t> Encode() const {
        Frame frame;
        {
            std::lock_guard lock(mutex_);
            frame = completed_;
        }
        using namespace Nightshade::RecentFrames;
        return frame.pixels ? Nightshade::RecentFrames::Encode(*frame.pixels, kWidth, kHeight,
            static_cast<double>(kWidth) / kHeight, PixelOrder::bgra, frame.flip) : std::vector<std::uint8_t>{};
    }

private:
    struct Frame {
        std::uint64_t sequence = 0;
        std::shared_ptr<const Pixels> pixels;
        bool flip = false;
    };

    // These two fields belong to the renderer thread. The completed frame crosses
    // from the readback callback to the session owner under the mutex.
    Clock::time_point next_capture_ = Clock::time_point::min();
    std::uint64_t sequence_ = 0;
    mutable std::mutex mutex_;
    Frame completed_;
};

} // namespace Eden
