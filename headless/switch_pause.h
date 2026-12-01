// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <optional>

namespace Eden::SwitchPause {

enum class Intent { none, pause, resume, emergency_exit };
enum class Phase { running, suspending_guest, suspending_timing, draining_renderer, paused,
                   resuming_timing, resuming_guest, exiting };
enum class Work { suspend_guest, suspend_timing, drain_renderer, resume_timing, resume_guest };

struct Command {
    std::uint64_t generation;
    Work work;
    bool operator==(const Command&) const = default;
};

// One instance belongs to one running game. Input or failure reporters may
// call Request from any thread; the game owner drives all transitions and
// dispatches commands to the workers. A worker applies the latest generation
// before acknowledging and keeps the renderer available to draining producers.
class Owner {
public:
    using Clock = std::chrono::steady_clock;
    static constexpr auto kHandshakeBudget = std::chrono::milliseconds(400);

    void Request(Intent intent) {
        if (intent == Intent::none) return;
        auto previous = requested_.load(std::memory_order_relaxed);
        while (previous != Intent::emergency_exit &&
               !requested_.compare_exchange_weak(previous, intent, std::memory_order_release,
                                                  std::memory_order_relaxed)) {}
    }

    void Poll(Clock::time_point now) {
        if (phase_ == Phase::exiting) return;
        const auto intent = ConsumeIntent();
        if (intent == Intent::emergency_exit) {
            Exit();
            return;
        }
        if (intent == Intent::pause && phase_ == Phase::running) {
            ++generation_;
            deadline_ = now + kHandshakeBudget;
            Set(Phase::suspending_guest, Work::suspend_guest);
        } else if (intent == Intent::resume && (phase_ == Phase::suspending_guest ||
            phase_ == Phase::suspending_timing || phase_ == Phase::draining_renderer || phase_ == Phase::paused)) {
            BeginResume(now);
        }
        if (now < deadline_ || !pending_) return;
        if (phase_ == Phase::resuming_timing || phase_ == Phase::resuming_guest) Exit();
        else BeginResume(now);
    }

    Phase State() const { return phase_; }
    bool Paused() const { return phase_ == Phase::paused; }

    // Only the owner hands a command to the corresponding worker. A new
    // generation supersedes the previous command rather than waiting for it.
    std::optional<Command> Dispatch() {
        if (!pending_ || dispatched_) return {};
        dispatched_ = true;
        return pending_;
    }

    void Acknowledge(Command command, bool success, Clock::time_point now) {
        Poll(now);
        if (!dispatched_ || pending_ != command) return;
        if (!success) {
            Exit();
            return;
        }
        switch (command.work) {
        case Work::suspend_guest:
            Set(Phase::suspending_timing, Work::suspend_timing);
            break;
        case Work::suspend_timing:
            // The timing thread may submit renderer work. Fence the renderer
            // only after both kinds of producer have reached a safe point.
            Set(Phase::draining_renderer, Work::drain_renderer);
            break;
        case Work::drain_renderer:
            Ready(Phase::paused);
            break;
        case Work::resume_timing:
            Set(Phase::resuming_guest, Work::resume_guest);
            break;
        case Work::resume_guest:
            Ready(Phase::running);
            break;
        }
    }

    bool TakeEmergencyExit() {
        if (phase_ != Phase::exiting || exit_delivered_) return false;
        exit_delivered_ = true;
        return true;
    }

private:
    Intent ConsumeIntent() {
        auto intent = requested_.load(std::memory_order_acquire);
        while (intent != Intent::none && intent != Intent::emergency_exit &&
               !requested_.compare_exchange_weak(intent, Intent::none, std::memory_order_acq_rel,
                                                  std::memory_order_acquire)) {}
        return intent;
    }

    void BeginResume(Clock::time_point now) {
        ++generation_;
        deadline_ = now + kHandshakeBudget;
        Set(Phase::resuming_timing, Work::resume_timing);
    }

    void Set(Phase phase, Work work) {
        phase_ = phase;
        pending_ = Command{generation_, work};
        dispatched_ = false;
    }

    void Ready(Phase phase) {
        phase_ = phase;
        pending_.reset();
        dispatched_ = false;
    }

    void Exit() {
        requested_.store(Intent::emergency_exit, std::memory_order_release);
        Ready(Phase::exiting);
    }

    std::atomic<Intent> requested_{Intent::none};
    Phase phase_ = Phase::running;
    Clock::time_point deadline_{};
    std::optional<Command> pending_;
    std::uint64_t generation_ = 0;
    bool dispatched_ = false;
    bool exit_delivered_ = false;
};

} // namespace Eden::SwitchPause
