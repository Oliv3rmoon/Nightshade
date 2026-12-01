// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#if !defined(PS5_NATIVE) && !defined(EDEN_PS5_OPENGL)
#include "switch_guest_eden_fixture.h"
#include "switch_renderer_drain.h"
#include "switch_timing_worker.h"
#include "core/core.h"
#include "core/hle/kernel/kernel.h"
#include "video_core/gpu.h"
#include "video_core/renderer_base.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <semaphore>
#include <stdexcept>
#include <thread>
#include <vector>

namespace Eden::SwitchPause {

// Holds a real null-renderer presentation for a bounded period.
class RenderFixtureHold {
public:
    void Arm() {
        completed_.store(false);
        armed_.store(true);
    }
    bool WaitForFrame() { return entered_.try_acquire_for(std::chrono::seconds(2)); }
    void Release() { release_.release(); }
    bool Completed() const { return completed_.load(); }

    void FrameDisplayed() {
        if (!armed_.exchange(false)) return;
        entered_.release();
        release_.try_acquire_for(std::chrono::seconds(2));
        completed_.store(true);
    }

private:
    std::atomic<bool> armed_{}, completed_{};
    std::binary_semaphore entered_{0}, release_{0};
};

void CheckEdenDeferredComposite(Core::System& system, RenderFixtureHold& hold);

inline void CheckEdenOwnerPause(Core::System& system, RenderFixtureHold& hold) {
    using namespace std::chrono_literals;
    CheckEdenGuestPause(system);
    if (!system.GPU().IsAsync() || system.GPU().Renderer().GetDeviceVendor() != "NULL")
        throw std::runtime_error("Switch pause fixture needs the asynchronous null renderer");
    CheckEdenDeferredComposite(system, hold);
    Owner owner;
    TimingWorker timing(system.CoreTiming());
    GuestWorker guest(system.CoreTiming(), system.Kernel(), *system.Kernel().ApplicationProcess());
    RendererDrain renderer(system.GPU());
    const auto move_to = [&](Intent intent, Phase target) {
        const auto deadline = Owner::Clock::now() + 1500ms;
        owner.Request(intent);
        while (owner.State() != target) {
            const auto now = Owner::Clock::now();
            if (now >= deadline) throw std::runtime_error("Switch pause fixture exceeded its probe deadline");
            owner.Poll(now);
            if (const auto reply = timing.Acknowledged()) owner.Acknowledge(*reply, true, now);
            if (const auto reply = guest.Acknowledged()) owner.Acknowledge(*reply, true, now);
            if (owner.State() != Phase::draining_renderer) renderer.Cancel();
            if (const auto reply = renderer.Acknowledged()) owner.Acknowledge(*reply, true, now);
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
                if (!renderer.Submit(*command))
                    throw std::runtime_error("Switch pause fixture renderer queue was unavailable");
                continue;
            }
        }
    };

    hold.Arm();
    system.GPU().RequestComposite(std::vector<Tegra::FramebufferConfig>(1), {});
    if (!hold.WaitForFrame()) throw std::runtime_error("Switch pause fixture could not hold the renderer worker");
    move_to(Intent::pause, Phase::draining_renderer);
    const auto waiting = system.GPU().TryCaptureSubmissionFence();
    if (!waiting || system.GPU().SubmissionFenceReached(*waiting) || renderer.Acknowledged() || hold.Completed())
        throw std::runtime_error("Switch pause fixture drained a held renderer submission");
    owner.Poll(Owner::Clock::now() + Owner::kHandshakeBudget);
    move_to(Intent::none, Phase::running);
    if (renderer.Acknowledged() || hold.Completed())
        throw std::runtime_error("Switch pause fixture did not cancel the delayed renderer wait");
    hold.Release();
    std::puts("EDEN_SWITCH_RENDERER_TIMEOUT_CANCELLED");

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
