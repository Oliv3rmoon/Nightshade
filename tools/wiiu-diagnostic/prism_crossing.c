// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#include <coreinit/cache.h>
#include <coreinit/memdefaultheap.h>
#include <coreinit/screen.h>
#include <coreinit/thread.h>
#include <coreinit/time.h>
#include <vpad/input.h>
#include <whb/proc.h>

int main(void) {
    WHBProcInit();
    OSScreenInit();
    const OSScreenID screens[] = {SCREEN_TV, SCREEN_DRC};
    void *buffers[2] = {0};
    uint32_t sizes[2] = {0};
    for (unsigned display = 0; display < 2; ++display) {
        sizes[display] = OSScreenGetBufferSizeEx(screens[display]);
        buffers[display] = MEMAllocFromDefaultHeapEx(sizes[display], 0x100);
        if (!buffers[display]) {
            WHBProcShutdown();
            return 1;
        }
        OSScreenSetBufferEx(screens[display], buffers[display]);
        OSScreenEnableEx(screens[display], TRUE);
    }
    for (unsigned frame = 0; frame < 600 && WHBProcIsRunning(); ++frame) {
        VPADStatus status = {0};
        VPADReadError error;
        const bool pressed = VPADRead(VPAD_CHAN_0, &status, 1, &error) > 0 && (status.hold & VPAD_BUTTON_A);
        for (unsigned display = 0; display < 2; ++display) {
            const uint32_t color = pressed ? 0xf49932ff : 0x236cd2ff;
            OSScreenClearBufferEx(screens[display], color);
            OSScreenPutFontEx(screens[display], 1, 1, "Prism Crossing");
            OSScreenPutFontEx(screens[display], 1, 3, pressed ? "A" : "Ready");
            DCFlushRange(buffers[display], sizes[display]);
            OSScreenFlipBuffersEx(screens[display]);
        }
        OSSleepTicks(OSMillisecondsToTicks(16));
    }
    WHBProcShutdown();
    return 0;
}
