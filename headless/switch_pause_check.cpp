// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#include "switch_pause.h"
#include "switch_pause_menu.h"

#include <array>
#include <cassert>
#include <cstdio>
#include <deque>
#include <thread>

namespace {
using namespace Eden::SwitchPause;
using namespace std::chrono_literals;

constexpr Owner::Clock::time_point start{};

Command Take(Owner& owner, Work work) {
    const auto command = owner.Dispatch();
    assert(command && command->work == work && !owner.Dispatch());
    return *command;
}

void Apply(Owner& owner, Work work, Owner::Clock::time_point now) {
    owner.Acknowledge(Take(owner, work), true, now);
}

void OrderedPause() {
    Owner owner;
    std::deque<unsigned> queue{1, 2};
    std::deque<unsigned> rendered;
    std::thread input([&] { owner.Request(Intent::pause); });
    input.join();
    owner.Poll(start);
    const auto guest = Take(owner, Work::suspend_guest);
    assert(owner.State() == Phase::suspending_guest && !owner.Paused());
    // The renderer makes space for the guest's outstanding submission before
    // the guest acknowledges suspension.
    rendered.push_back(queue.front());
    queue.pop_front();
    queue.push_back(3);
    owner.Acknowledge(guest, true, start + 1ms);
    const auto timing = Take(owner, Work::suspend_timing);
    assert(owner.State() == Phase::suspending_timing && !owner.Paused());

    rendered.push_back(queue.front());
    queue.pop_front();
    queue.push_back(4); // a last composition from timing before its pause
    owner.Acknowledge(timing, true, start + 2ms);
    const auto renderer = Take(owner, Work::drain_renderer);
    assert(owner.State() == Phase::draining_renderer && !owner.Paused());
    while (!queue.empty()) {
        rendered.push_back(queue.front());
        queue.pop_front();
    }
    assert((rendered == std::deque<unsigned>{1, 2, 3, 4}));
    owner.Acknowledge(renderer, true, start + 3ms);
    assert(owner.Paused() && !owner.TakeEmergencyExit());
    owner.Poll(start + 1h);
    assert(owner.Paused() && !owner.Dispatch());

    std::thread resume([&] { owner.Request(Intent::resume); });
    resume.join();
    owner.Poll(start + 1h + 1ms);
    Apply(owner, Work::resume_timing, start + 1h + 2ms);
    assert(owner.State() == Phase::resuming_guest);
    Apply(owner, Work::resume_guest, start + 1h + 3ms);
    assert(owner.State() == Phase::running && !owner.Dispatch() && !owner.TakeEmergencyExit());
}

void CancellationAndLateAcknowledgments() {
    Owner owner;
    owner.Request(Intent::pause);
    owner.Poll(start);
    const auto delayed = Take(owner, Work::suspend_guest);
    owner.Request(Intent::resume);
    owner.Poll(start + 1ms);
    owner.Acknowledge(delayed, true, start + 2ms);
    Apply(owner, Work::resume_timing, start + 3ms);
    Apply(owner, Work::resume_guest, start + 4ms);

    owner.Request(Intent::pause);
    owner.Poll(start + 5ms);
    const auto actual = Take(owner, Work::suspend_guest);
    assert(actual.generation > delayed.generation);
    owner.Acknowledge(delayed, false, start + 6ms);
    assert(owner.State() == Phase::suspending_guest && !owner.TakeEmergencyExit());
    owner.Acknowledge(actual, true, start + 7ms);
    Apply(owner, Work::suspend_timing, start + 8ms);
    const auto drain = Take(owner, Work::drain_renderer);
    // A result for the correct operation in the wrong sequence is ignored.
    owner.Acknowledge({actual.generation, Work::resume_guest}, true, start + 9ms);
    assert(owner.State() == Phase::draining_renderer && !owner.Paused());
    owner.Acknowledge(drain, true, start + 10ms);
    assert(owner.Paused());
}

void AcknowledgmentMustFollowDispatch() {
    Owner owner;
    owner.Request(Intent::pause);
    owner.Poll(start);
    owner.Acknowledge({1, Work::suspend_guest}, true, start + 1ms);
    assert(owner.State() == Phase::suspending_guest);
    Apply(owner, Work::suspend_guest, start + 2ms);
    assert(owner.State() == Phase::suspending_timing);
}

void BoundedTimeouts() {
    constexpr auto deadline = Owner::kHandshakeBudget;
    for (const Work stalled : {Work::suspend_guest, Work::suspend_timing, Work::drain_renderer}) {
        Owner owner;
        owner.Request(Intent::pause);
        owner.Poll(start);
        if (stalled != Work::suspend_guest) Apply(owner, Work::suspend_guest, start + 1ms);
        if (stalled == Work::drain_renderer) Apply(owner, Work::suspend_timing, start + 2ms);
        const auto delayed = Take(owner, stalled);
        owner.Acknowledge(delayed, true, start + deadline);
        assert(owner.State() == Phase::resuming_timing && !owner.Paused());
        Apply(owner, Work::resume_timing, start + deadline + 1ms);
        Apply(owner, Work::resume_guest, start + deadline + 2ms);
        assert(owner.State() == Phase::running && !owner.TakeEmergencyExit());
    }
    for (const Work stalled : {Work::resume_timing, Work::resume_guest}) {
        Owner owner;
        owner.Request(Intent::pause);
        owner.Poll(start);
        Take(owner, Work::suspend_guest);
        owner.Poll(start + deadline);
        if (stalled == Work::resume_guest) Apply(owner, Work::resume_timing, start + deadline + 1ms);
        const auto delayed = Take(owner, stalled);
        owner.Acknowledge(delayed, true, start + 2 * deadline);
        assert(owner.State() == Phase::exiting && owner.TakeEmergencyExit() && !owner.TakeEmergencyExit());
    }
}

void EmergencyExitAtEveryPhase() {
    constexpr std::array stages{Phase::running, Phase::suspending_guest, Phase::suspending_timing,
        Phase::draining_renderer, Phase::paused, Phase::resuming_timing, Phase::resuming_guest};
    for (std::size_t i = 0; i < stages.size(); ++i) {
        Owner owner;
        if (i >= 1) { owner.Request(Intent::pause); owner.Poll(start); }
        if (i >= 2) Apply(owner, Work::suspend_guest, start + 1ms);
        if (i >= 3) Apply(owner, Work::suspend_timing, start + 2ms);
        if (i >= 4) Apply(owner, Work::drain_renderer, start + 3ms);
        if (i >= 5) { owner.Request(Intent::resume); owner.Poll(start + 4ms); }
        if (i >= 6) Apply(owner, Work::resume_timing, start + 5ms);
        assert(owner.State() == stages[i]);
        const auto delayed = owner.Dispatch();
        std::thread failure([&] { owner.Request(Intent::emergency_exit); });
        failure.join();
        owner.Request(Intent::pause); // a new input cannot swallow the failure
        if (delayed) owner.Acknowledge(*delayed, true, start + 6ms);
        else owner.Poll(start + 6ms);
        assert(owner.State() == Phase::exiting && owner.TakeEmergencyExit() && !owner.TakeEmergencyExit());
        assert(!owner.Dispatch() && !owner.Paused());
    }
}

void WorkerFailureRequestsExit() {
    Owner owner;
    owner.Request(Intent::pause);
    owner.Poll(start);
    Apply(owner, Work::suspend_guest, start + 1ms);
    Apply(owner, Work::suspend_timing, start + 2ms);
    owner.Acknowledge(Take(owner, Work::drain_renderer), false, start + 3ms);
    assert(owner.State() == Phase::exiting && owner.TakeEmergencyExit());
}

void MenuTicketAndControllerRelease() {
    MenuSurface menu;
    const auto first = menu.Open();
    const auto first_request = menu.Request();
    assert(MenuSurface::Ticket(menu.Request()) == first && MenuSurface::Choice(menu.Request()) == Item::resume);
    menu.Hide();
    const auto second = menu.Open();
    const auto second_resume = menu.Request();
    menu.Report(first_request, MenuSurface::Result::shown);
    assert(first != second && menu.Shown(second_resume) == MenuSurface::Result::waiting);
    menu.Report(second_resume, MenuSurface::Result::shown);
    menu.Select(second, Item::library);
    assert(menu.Shown(menu.Request()) == MenuSurface::Result::waiting);
    menu.Report(menu.Request(), MenuSurface::Result::shown);
    assert(menu.Shown(menu.Request()) == MenuSurface::Result::shown && MenuSurface::Choice(menu.Request()) == Item::library);
    menu.Hide();
    assert(!menu.Request());

    MenuInput input;
    assert(!input.Filter(1));
    input.Capture(true);
    assert(input.Filter(1) && !input.TakePressed());
    assert(input.Filter(0) && input.Filter(2) && input.TakePressed() == 2);
    assert(input.Filter(2) && !input.TakePressed());
    input.Capture(false);
    assert(input.Filter(2) && !input.TakePressed());
    assert(!input.Filter(0) && !input.Filter(2));
    MenuInput connected_during_pause;
    connected_during_pause.Capture(true, true);
    assert(connected_during_pause.Filter(2) && !connected_during_pause.TakePressed());
    assert(connected_during_pause.Filter(0) && connected_during_pause.Filter(2) &&
           connected_during_pause.TakePressed() == 2);
}
} // namespace

int main() {
    OrderedPause();
    CancellationAndLateAcknowledgments();
    AcknowledgmentMustFollowDispatch();
    BoundedTimeouts();
    EmergencyExitAtEveryPhase();
    WorkerFailureRequestsExit();
    MenuTicketAndControllerRelease();
    std::puts("PASS: Switch owner pause drains producers in order, verifies resume, rejects stale work and delivers one emergency exit");
}
