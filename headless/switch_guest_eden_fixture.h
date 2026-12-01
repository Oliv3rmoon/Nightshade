// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "switch_guest_worker.h"
#include "core/core.h"
#include "core/hle/kernel/kernel.h"

#include <cstdio>
#include <source_location>
#include <stdexcept>
#include <thread>

namespace Eden::SwitchPause {

inline void CheckEdenGuestPause(Core::System& system) {
    using namespace std::chrono_literals;
    const auto require = [](bool ok, std::source_location where = std::source_location::current()) {
        if (!ok) throw std::runtime_error("Switch guest safe-point fixture failed at line " +
                                          std::to_string(where.line()));
    };
    const auto wait = [&](auto&& done, std::source_location where = std::source_location::current()) {
        const auto deadline = Owner::Clock::now() + 2s;
        while (!done()) {
            require(Owner::Clock::now() < deadline, where);
            std::this_thread::sleep_for(1ms);
        }
    };
    auto& kernel = system.Kernel();
    auto* const application = kernel.ApplicationProcess();
    require(application != nullptr);
    auto& timing = system.CoreTiming();
    GuestWorker worker(timing, kernel, *application);
    Owner owner;

    const auto after_attempt = [&] {
        auto ran = std::make_shared<std::atomic<bool>>(false);
        const auto barrier = Core::Timing::CreateEvent("Original guest safe-point test barrier",
            [ran](s64, auto) { ran->store(true); return std::nullopt; });
        timing.ScheduleEvent(0ns, barrier);
        wait([&] { return ran->load(); });
    };
    const auto receive = [&](Command expected) {
        std::optional<Command> reply;
        wait([&] { return (reply = worker.Acknowledged()).has_value(); });
        require(reply == expected);
    };

    const auto start = Owner::Clock::now();
    owner.Request(Intent::pause);
    owner.Poll(start);
    const auto pause = owner.Dispatch();
    require(pause && pause->work == Work::suspend_guest);
    std::optional<Command> resume;
    const auto cancelled = start + Owner::kHandshakeBudget;
    {
        // Use the actual guest process lock, held on the real game owner.
        Kernel::KScopedLightLock list{application->GetListLock()};
        require(worker.Submit(*pause));
        after_attempt();
        require(!worker.Acknowledged());
        owner.Poll(cancelled);
        const auto timer = owner.Dispatch();
        require(timer && timer->work == Work::resume_timing && timer->generation != pause->generation);
        // This path expires before guest acknowledgement, so timing was never paused.
        require(timing.IsRunning());
        owner.Acknowledge(*timer, true, cancelled);
        resume = owner.Dispatch();
        require(resume && resume->work == Work::resume_guest && worker.Submit(*resume));
        after_attempt();
        require(!worker.Acknowledged() && !owner.TakeEmergencyExit());
    }
    receive(*resume);
    owner.Acknowledge(*resume, true, cancelled);
    require(owner.State() == Phase::running && !worker.Submit(*pause));
    std::fputs("EDEN_SWITCH_GUEST_TIMEOUT_CANCELLED\n", stderr);

    const Command suspend_again{resume->generation + 1, Work::suspend_guest};
    require(worker.Submit(suspend_again));
    receive(suspend_again);
    Kernel::KScopedAutoObject<Kernel::KThread> preserved(kernel);
    {
        Kernel::KScopedLightLock list{application->GetListLock()};
        Kernel::KScopedSchedulerLock schedule{kernel};
        for (auto& thread : application->GetThreadList()) {
            require(thread.IsSuspendRequested(Kernel::SuspendType::Frontend));
            if (preserved.IsNull() && thread.IsUserThread() && !thread.IsTerminationRequested())
                preserved.SetObject(&thread);
        }
        require(preserved.IsNotNull());
        preserved->RequestSuspend(kernel, Kernel::SuspendType::System);
    }
    const Command resume_again{suspend_again.generation + 1, Work::resume_guest};
    require(worker.Submit(resume_again));
    receive(resume_again);
    {
        Kernel::KScopedSchedulerLock schedule{kernel};
        require(!preserved->IsSuspendRequested(Kernel::SuspendType::Frontend));
        require(preserved->IsSuspendRequested(Kernel::SuspendType::System));
        preserved->Resume(kernel, Kernel::SuspendType::System);
    }
    std::fputs("EDEN_SWITCH_GUEST_SAFE_POINT_VERIFIED\n", stderr);
}

} // namespace Eden::SwitchPause
