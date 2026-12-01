// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "switch_pause.h"
#include "core/core_timing.h"

#include <utility>

namespace Eden::SwitchPause {

// The game owner alone calls this bridge. Only the real timer thread can
// acknowledge the newest ticket, after leaving an in-flight callback.
class TimingWorker {
public:
    explicit TimingWorker(Core::Timing::CoreTiming& timing) : timing_(timing) {}

    bool Submit(Command command) {
        if (!timing_.HasStarted() ||
            (command.work != Work::suspend_timing && command.work != Work::resume_timing)) return false;
        pending_.emplace(command, timing_.RequestPause(command.work == Work::suspend_timing));
        return true;
    }

    std::optional<Command> Acknowledged() {
        if (!pending_ || !timing_.PauseAcknowledged(pending_->second)) return {};
        const auto command = pending_->first;
        pending_.reset();
        return command;
    }

private:
    Core::Timing::CoreTiming& timing_;
    std::optional<std::pair<Command, u64>> pending_;
};

} // namespace Eden::SwitchPause
