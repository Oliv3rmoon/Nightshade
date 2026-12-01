// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#include "switch_pause_eden_fixture.h"
#include "video_core/host1x/host1x.h"

namespace Eden::SwitchPause {

void CheckEdenDeferredComposite(Core::System& system, RenderFixtureHold& hold) {
    using namespace std::chrono_literals;
    auto& gpu = system.GPU();
    auto& syncpoints = system.Host1x().GetSyncpointManager();
    // The original CPU-only fixture has no GPU channel or outstanding guest fences here.
    constexpr s32 syncpoint = Service::Nvidia::MaxSyncPoints - 1;
    const auto initial = syncpoints.GetGuestSyncpointValue(syncpoint);
    const Command first{1, Work::drain_renderer}, second{2, Work::drain_renderer};
    RendererDrain drain(gpu);
    const auto verify = [](bool ok) {
        if (!ok) throw std::runtime_error("Switch pause fixture failed its Host1x deferred composite check");
    };
    const auto wait_for = [&](auto&& predicate) {
        const auto end = Owner::Clock::now() + 1s;
        while (!predicate()) {
            verify(Owner::Clock::now() < end);
            std::this_thread::sleep_for(1ms);
        }
    };

    gpu.RequestComposite(std::vector<Tegra::FramebufferConfig>(1),
                         {{syncpoint, initial + 1}, {syncpoint, initial + 2}});
    std::optional<Tegra::GPU::SubmissionFence> submitted;
    wait_for([&] { return (submitted = gpu.TryCaptureSubmissionFence()).has_value(); });
    wait_for([&] { return gpu.CurrentSyncRequestFence() >= submitted->sync_requests; });
    verify(drain.Submit(first) && !drain.Acknowledged());
    drain.Cancel();
    verify(!drain.Acknowledged());
    std::puts("EDEN_SWITCH_DEFERRED_COMPOSITE_CANCELLED");

    syncpoints.IncrementGuest(syncpoint);
    verify(drain.Submit(second) && !drain.Acknowledged() && !gpu.SubmissionFenceReached(*submitted));
    hold.Arm();
    std::jthread signal([&] { syncpoints.IncrementGuest(syncpoint); });
    verify(hold.WaitForFrame() && !hold.Completed());
    verify(!drain.Acknowledged() && !gpu.SubmissionFenceReached(*submitted));
    hold.Release();
    signal.join();
    std::optional<Command> reply;
    wait_for([&] { return (reply = drain.Acknowledged()).has_value(); });
    verify(reply == second && hold.Completed() && gpu.SubmissionFenceReached(*submitted));
    std::puts("EDEN_SWITCH_DEFERRED_COMPOSITE_PRESENTED");
}

} // namespace Eden::SwitchPause
