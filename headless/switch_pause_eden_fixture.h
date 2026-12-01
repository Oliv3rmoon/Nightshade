// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#if !defined(PS5_NATIVE) && !defined(EDEN_PS5_OPENGL)
#include "switch_guest_eden_fixture.h"
#include "switch_pause_session.h"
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
    Session pause(system.CoreTiming(), system.Kernel(), *system.Kernel().ApplicationProcess(), system.GPU());
    const auto move_to = [&](Intent intent, Phase target) {
        const auto deadline = Owner::Clock::now() + 1500ms;
        pause.Request(intent);
        while (pause.State() != target) {
            const auto now = Owner::Clock::now();
            if (now >= deadline) throw std::runtime_error("Switch pause fixture exceeded its probe deadline");
            pause.Tick(now);
            if (pause.TakeEmergencyExit())
                throw std::runtime_error("Switch pause fixture did not reach its owner state");
            if (pause.State() != target) std::this_thread::sleep_for(1ms);
        }
    };

    hold.Arm();
    system.GPU().RequestComposite(std::vector<Tegra::FramebufferConfig>(1), {});
    if (!hold.WaitForFrame()) throw std::runtime_error("Switch pause fixture could not hold the renderer worker");
    move_to(Intent::pause, Phase::draining_renderer);
    const auto waiting = system.GPU().TryCaptureSubmissionFence();
    if (!waiting || system.GPU().SubmissionFenceReached(*waiting) || !pause.RendererWaiting() || hold.Completed())
        throw std::runtime_error("Switch pause fixture drained a held renderer submission");
    pause.Tick(Owner::Clock::now() + Owner::kHandshakeBudget);
    move_to(Intent::none, Phase::running);
    if (pause.RendererWaiting() || hold.Completed())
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
