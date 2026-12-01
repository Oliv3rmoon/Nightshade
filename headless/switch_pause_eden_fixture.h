// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#if !defined(PS5_NATIVE) && !defined(EDEN_PS5_OPENGL)
#include "switch_guest_eden_fixture.h"
#include "switch_timing_worker.h"
#include "core/core.h"
#include "core/hle/kernel/kernel.h"
#include "video_core/gpu.h"

#include <cstdio>
#include <stdexcept>
#include <thread>

namespace Eden::SwitchPause {

// The null-renderer fixture exercises the pinned guest and timing workers.
// Its blocking GPU call is fixture-only.
inline void CheckEdenOwnerPause(Core::System& system) {
    using namespace std::chrono_literals;
    CheckEdenGuestPause(system);
    Owner owner;
    TimingWorker timing(system.CoreTiming());
    GuestWorker guest(system.CoreTiming(), system.Kernel(), *system.Kernel().ApplicationProcess());
    const auto move_to = [&](Intent intent, Phase target) {
        owner.Request(intent);
        while (owner.State() != target) {
            const auto now = Owner::Clock::now();
            owner.Poll(now);
            if (const auto reply = timing.Acknowledged()) owner.Acknowledge(*reply, true, now);
            if (const auto reply = guest.Acknowledged()) owner.Acknowledge(*reply, true, now);
            if (owner.TakeEmergencyExit())
                throw std::runtime_error("Switch pause fixture did not reach its owner state");
            const auto command = owner.Dispatch();
            if (!command) {
                std::this_thread::sleep_for(1ms);
                continue;
            }
            switch (command->work) {
            case Work::suspend_guest:
            case Work::resume_guest:
                if (!guest.Submit(*command))
                    throw std::runtime_error("Switch pause fixture guest worker was unavailable");
                continue;
            case Work::suspend_timing:
            case Work::resume_timing:
                if (!timing.Submit(*command))
                    throw std::runtime_error("Switch pause fixture timing worker was unavailable");
                continue;
            case Work::drain_renderer:
                system.GPU().WaitForIdle();
                break;
            }
            owner.Acknowledge(*command, true, Owner::Clock::now());
        }
    };
    for (unsigned pass = 0; pass < 2; ++pass) {
        move_to(Intent::pause, Phase::paused);
        if (system.CoreTiming().IsRunning())
            throw std::runtime_error("Eden timing still ran during the Switch owner pause fixture");
        std::printf("EDEN_SWITCH_OWNER_PAUSED pass=%u\n", pass + 1);
        std::this_thread::sleep_for(25ms);
        move_to(Intent::resume, Phase::running);
        if (!system.CoreTiming().IsRunning())
            throw std::runtime_error("Eden timing did not resume in the Switch owner pause fixture");
        std::printf("EDEN_SWITCH_OWNER_RESUMED pass=%u\n", pass + 1);
    }
}

} // namespace Eden::SwitchPause
#endif
