// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#include "switch_timing_worker.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <semaphore>
#include <thread>

namespace {
using namespace std::chrono_literals;
using namespace Eden::SwitchPause;
using Core::Timing::CoreTiming;
using Core::Timing::CreateEvent;

#define REQUIRE(condition)                                                                                \
    do {                                                                                                  \
        if (!(condition)) {                                                                               \
            std::fprintf(stderr, "Switch timing fixture failed on line %d: %s\n", __LINE__, #condition); \
            std::abort();                                                                                 \
        }                                                                                                 \
    } while (false)

template <typename Predicate>
void WaitFor(Predicate predicate) {
    const auto until = Owner::Clock::now() + 2s;
    while (!predicate()) {
        REQUIRE(Owner::Clock::now() < until);
        std::this_thread::sleep_for(1ms);
    }
}

Command Take(Owner& owner, Work expect) {
    const auto cmd = owner.Dispatch();
    REQUIRE(cmd && cmd->work == expect);
    return *cmd;
}

void DelayedCallback(CoreTiming& timing) {
    std::binary_semaphore release{0};
    std::atomic<bool> entered{false}, returned{false};
    const auto blocked = CreateEvent("original delayed Switch timer", [&](s64, std::chrono::nanoseconds) {
        entered = true;
        release.acquire();
        returned = true;
        return std::nullopt;
    });
    timing.ScheduleEvent(0ns, blocked);
    WaitFor([&] { return entered.load(); });

    Owner owner;
    TimingWorker worker(timing);
    constexpr Owner::Clock::time_point start{};
    owner.Request(Intent::pause);
    owner.Poll(start);
    owner.Acknowledge(Take(owner, Work::suspend_guest), true, start); // guest safe point fixture
    const auto suspend = Take(owner, Work::suspend_timing);
    REQUIRE(worker.Submit(suspend));
    REQUIRE(!worker.Acknowledged() && !returned && timing.IsRunning());

    // The real timing callback is still held. The game owner reaches its
    // pause deadline and can request resume before this callback returns.
    owner.Poll(start + Owner::kHandshakeBudget);
    const auto resume = Take(owner, Work::resume_timing);
    REQUIRE(resume.generation != suspend.generation && worker.Submit(resume));
    REQUIRE(!worker.Acknowledged() && !returned);
    release.release();
    std::optional<Command> reply;
    WaitFor([&] { return (reply = worker.Acknowledged()).has_value(); });
    REQUIRE(returned && reply == resume && timing.IsRunning());
    const auto resumed = start + Owner::kHandshakeBudget + 1ms;
    owner.Acknowledge(*reply, true, resumed);
    owner.Acknowledge(Take(owner, Work::resume_guest), true, resumed);
    REQUIRE(owner.State() == Phase::running && !owner.TakeEmergencyExit());

    // On a second callback, let the pause apply. Work queued behind the
    // in-flight callback must remain pending until the timer resumes.
    entered = false;
    returned = false;
    timing.ScheduleEvent(0ns, blocked);
    WaitFor([&] { return entered.load(); });
    std::atomic<bool> next_ran{false};
    const auto next = CreateEvent("original event behind paused callback", [&](s64, std::chrono::nanoseconds) {
        next_ran = true;
        return std::nullopt;
    });
    timing.ScheduleEvent(0ns, next);
    const auto delayed_pause = timing.RequestPause(true);
    REQUIRE(!timing.PauseAcknowledged(delayed_pause) && !returned);
    release.release();
    WaitFor([&] { return timing.PauseAcknowledged(delayed_pause); });
    REQUIRE(returned && !next_ran && !timing.IsRunning());
    const auto restart = timing.RequestPause(false);
    WaitFor([&] { return timing.PauseAcknowledged(restart) && next_ran.load(); });
}

void PauseWakesIdleWorker(CoreTiming& timing) {
    // Wait until the real timer has parked on its empty event queue.
    WaitFor([&] { return !timing.HasPendingEvents(); });
    const auto pause = timing.RequestPause(true);
    WaitFor([&] { return timing.PauseAcknowledged(pause); });
    REQUIRE(!timing.IsRunning());
    const auto next_pause = timing.RequestPause(true);
    REQUIRE(next_pause != pause && !timing.PauseAcknowledged(pause));
    WaitFor([&] { return timing.PauseAcknowledged(next_pause); });

    std::atomic<bool> ran{false};
    const auto queued = CreateEvent("original event awaiting resume", [&](s64, std::chrono::nanoseconds) {
        ran = true;
        return std::nullopt;
    });
    timing.ScheduleEvent(0ns, queued);
    std::this_thread::sleep_for(20ms);
    REQUIRE(!ran && !timing.IsRunning() && timing.PauseAcknowledged(next_pause));
    const auto resume = timing.RequestPause(false);
    REQUIRE(!timing.PauseAcknowledged(next_pause));
    WaitFor([&] { return timing.PauseAcknowledged(resume) && ran.load(); });
    REQUIRE(timing.IsRunning());
}
} // namespace

int main() {
    CoreTiming timing;
    timing.SetMulticore(true);
    timing.Initialize([] {});
    WaitFor([&] { return timing.HasStarted(); });
    timing.SyncPause(false);
    REQUIRE(timing.IsRunning());
    DelayedCallback(timing);
    PauseWakesIdleWorker(timing);
    timing.SyncPause(true);
    REQUIRE(!timing.IsRunning());
    std::puts("PASS: real pinned Eden timer delayed callback cancellation, exact worker tags, idle wake, pause, resume and reset");
}
