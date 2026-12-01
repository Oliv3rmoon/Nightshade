// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "switch_guest_worker.h"
#include "switch_renderer_drain.h"
#include "switch_timing_worker.h"

namespace Eden::SwitchPause {

// One gameplay thread owns these workers until the game begins teardown.
class Session {
public:
    Session(Core::Timing::CoreTiming& timing, Kernel::KernelCore& kernel,
            Kernel::KProcess& process, Tegra::GPU& gpu)
        : clock_(timing), timing_(timing), guest_(timing, kernel, process), renderer_(gpu) {}

    ~Session() {
        if (owner_.State() != Phase::running && clock_.HasStarted()) {
            // A failed/emergency exit still needs the timer available to shut down the core.
            (void)clock_.RequestPause(false);
        }
    }

    void Request(Intent intent) { owner_.Request(intent); }
    Phase State() const { return owner_.State(); }
    bool TakeEmergencyExit() { return owner_.TakeEmergencyExit(); }
    bool RendererWaiting() const { return renderer_.Waiting(); }

    void Tick(Owner::Clock::time_point now) {
        owner_.Poll(now);
        if (const auto reply = timing_.Acknowledged()) owner_.Acknowledge(*reply, true, now);
        if (const auto reply = guest_.Acknowledged()) owner_.Acknowledge(*reply, true, now);
        if (owner_.State() != Phase::draining_renderer) renderer_.Cancel();
        if (const auto reply = renderer_.Acknowledged()) owner_.Acknowledge(*reply, true, now);

        if (const auto command = owner_.Dispatch()) {
            bool submitted = false;
            switch (command->work) {
            case Work::suspend_guest:
            case Work::resume_guest:
                submitted = guest_.Submit(*command);
                break;
            case Work::suspend_timing:
            case Work::resume_timing:
                submitted = timing_.Submit(*command);
                break;
            case Work::drain_renderer:
                submitted = renderer_.Submit(*command);
                break;
            }
            if (!submitted) owner_.Acknowledge(*command, false, now);
        }
    }

private:
    Owner owner_;
    Core::Timing::CoreTiming& clock_;
    TimingWorker timing_;
    GuestWorker guest_;
    RendererDrain renderer_;
};

} // namespace Eden::SwitchPause
