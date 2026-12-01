// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "switch_pause.h"
#include "video_core/gpu.h"

namespace Eden::SwitchPause {

// The owner can abandon a wait without injecting or removing any GPU work.
// This observes the accepted worker prefix and deferred composites. A live
// menu also needs a host device fence and control of later submissions.
class RendererDrain {
public:
    explicit RendererDrain(Tegra::GPU& gpu) : gpu_(gpu) {}

    bool Submit(Command command) {
        if (command.work != Work::drain_renderer || command.generation <= last_generation_) return false;
        last_generation_ = command.generation;
        pending_ = command;
        fence_.reset();
        return true;
    }

    void Cancel() {
        pending_.reset();
        fence_.reset();
    }

    bool Waiting() const { return pending_.has_value(); }

    std::optional<Command> Acknowledged() {
        if (!pending_) return {};
        if (!fence_) fence_ = gpu_.TryCaptureSubmissionFence();
        if (!fence_ || !gpu_.SubmissionFenceReached(*fence_)) return {};
        const auto reply = pending_;
        Cancel();
        return reply;
    }

private:
    Tegra::GPU& gpu_;
    std::uint64_t last_generation_ = 0;
    std::optional<Command> pending_;
    std::optional<Tegra::GPU::SubmissionFence> fence_;
};

} // namespace Eden::SwitchPause
