// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "switch_pause.h"
#include "core/core_timing.h"
#include "core/hle/kernel/k_process.h"

#include <memory>

namespace Eden::SwitchPause {

// The owner submits and polls. Eden's timer has a registered kernel thread
// and performs each attempt outside the game's owner and watchdog.
class GuestWorker {
public:
    GuestWorker(Core::Timing::CoreTiming& timing, Kernel::KernelCore& kernel,
                Kernel::KProcess& game)
        : timing_(timing), shared_(std::make_shared<Shared>(kernel, game)),
          event_(Core::Timing::CreateEvent("FrontendGuestPause", [state = shared_](s64, auto) {
              const auto request = state->requested.load(std::memory_order_acquire);
              if (request && state->game->TrySetFrontendPaused(state->kernel, (request & 1) != 0))
                  state->acknowledged.store(request, std::memory_order_release);
              state->scheduled.store(false, std::memory_order_release);
              return std::nullopt;
          })) {}

    GuestWorker(const GuestWorker&) = delete;
    GuestWorker& operator=(const GuestWorker&) = delete;

    // Destroy before session teardown. CoreTiming drains any running event
    // before the kernel is destroyed. Cancel a live pause with resume_guest.
    ~GuestWorker() { shared_->requested.store(0, std::memory_order_release); }

    bool Submit(Command command) {
        if (!timing_.HasStarted() || command.generation <= last_generation_ ||
            (command.work != Work::suspend_guest && command.work != Work::resume_guest)) return false;
        last_generation_ = command.generation;
        pending_ = command;
        shared_->requested.store(Ticket(command), std::memory_order_release);
        Schedule();
        return true;
    }

    std::optional<Command> Acknowledged() {
        if (!pending_) return {};
        if (shared_->acknowledged.load(std::memory_order_acquire) != Ticket(*pending_)) {
            Schedule();
            return {};
        }
        const auto reply = pending_;
        pending_.reset();
        return reply;
    }

private:
    struct Shared {
        Shared(Kernel::KernelCore& kernel_, Kernel::KProcess& game_)
            : kernel(kernel_), game(kernel_, &game_) {}

        Kernel::KernelCore& kernel;
        Kernel::KScopedAutoObject<Kernel::KProcess> game;
        std::atomic<std::uint64_t> requested{};
        std::atomic<std::uint64_t> acknowledged{};
        std::atomic<bool> scheduled{};
    };

    static std::uint64_t Ticket(Command command) {
        return (command.generation << 1) |
               static_cast<std::uint64_t>(command.work == Work::suspend_guest);
    }

    void Schedule() {
        if (!shared_->scheduled.exchange(true, std::memory_order_acq_rel))
            timing_.ScheduleEvent(std::chrono::nanoseconds::zero(), event_);
    }

    Core::Timing::CoreTiming& timing_;
    std::shared_ptr<Shared> shared_;
    std::shared_ptr<Core::Timing::EventType> event_;
    std::uint64_t last_generation_ = 0;
    std::optional<Command> pending_;
};

} // namespace Eden::SwitchPause
