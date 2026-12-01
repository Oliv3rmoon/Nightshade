// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <EGL/egl.h>
#include <atomic>
#include <cstdint>
#include <future>
#include <functional>
#include <memory>
#include <vector>
#include "core/frontend/emu_window.h"
#ifdef NIGHTSHADE_ENABLE_SWITCH_PAUSE_MENU
#include "switch_pause_menu.h"
#endif

namespace VideoCore { class RendererBase; }
namespace Core { class System; }
namespace Eden {
class SwitchRecentFrame;
void ToggleHud();
class GraphicsWindow final : public Core::Frontend::EmuWindow {
public:
    explicit GraphicsWindow(bool use_vulkan = false);
    ~GraphicsWindow() override;
#ifdef EDEN_GPU_PROBE
    void RunGpuProbe();
#endif
    void CheckPresentation(Core::Frontend::GraphicsContext& context);
    void SetSystem(Core::System& value) { system = &value; }
#ifdef NIGHTSHADE_ENABLE_SWITCH_PAUSE_MENU
    bool SupportsPauseMenu() const { return !vulkan; }
    SwitchPause::MenuSurface& PauseMenu() { return pause_menu; }
#endif
    std::shared_future<bool> CaptureNextFrame(VideoCore::RendererBase& renderer,
                                            std::function<void()> on_complete);
    void EnableRecentFrameCapture();
    std::vector<std::uint8_t> RecentFrame() const;
    bool IsShown() const override { return true; }
    void OnFrameDisplayed() override;
    std::unique_ptr<Core::Frontend::GraphicsContext> CreateSharedContext() const override;
private:
    bool vulkan{};
    bool splash_hidden{};
    bool first_frame_reported{};
    double frame_sample_start{-1}, frame_sample_last{}, frame_sample_worst{};
    unsigned frame_sample_count{}, frame_total{};
    EGLDisplay display{EGL_NO_DISPLAY};
    EGLConfig config{};
    EGLContext root{EGL_NO_CONTEXT};
    mutable std::atomic<bool> window_context{};
    EGLSurface surface{EGL_NO_SURFACE};
    Core::System* system{};
    std::shared_ptr<SwitchRecentFrame> recent_frame;
#ifdef NIGHTSHADE_ENABLE_SWITCH_PAUSE_MENU
    mutable SwitchPause::MenuSurface pause_menu;
#endif
};
}
