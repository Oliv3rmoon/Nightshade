// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
// Original Wii homebrew diagnostic using the emulated Wii Remote.
#include <gccore.h>
#include <ogc/color.h>
#include <stdbool.h>
#include <wiiuse/wpad.h>

static void Paint(const GXRModeObj *mode, volatile u32 *pixels, bool active) {
    for (unsigned y = 0; y < mode->xfbHeight; ++y) {
        for (unsigned x = 0; x < mode->fbWidth / 2; ++x) {
            const bool panel = x > mode->fbWidth / 8 && x < 3 * mode->fbWidth / 8 &&
                               y > mode->xfbHeight / 5 && y < 4 * mode->xfbHeight / 5;
            const u32 sky = y < mode->xfbHeight / 2 ? COLOR_BLACK : COLOR_WHITE;
            const u32 beacon = y < mode->xfbHeight / 2 ? COLOR_RED : COLOR_BLUE;
            *pixels++ = panel ? (active ? COLOR_GREEN : beacon) : sky;
        }
    }
}

int main(void) {
    VIDEO_Init();
    GXRModeObj *mode = VIDEO_GetPreferredMode(NULL);
    volatile u32 *pixels = MEM_K0_TO_K1(SYS_AllocateFramebuffer(mode));
    VIDEO_Configure(mode);
    Paint(mode, pixels, false);
    VIDEO_SetNextFramebuffer((void *)pixels);
    VIDEO_SetBlack(FALSE);
    VIDEO_Flush();
    VIDEO_WaitVSync();
    if (mode->viTVMode & VI_NON_INTERLACE) VIDEO_WaitVSync();

    WPAD_Init();
    bool active = false;
    for (;;) {
        VIDEO_WaitVSync();
        WPAD_ScanPads();
        const bool pressed = (WPAD_ButtonsHeld(WPAD_CHAN_0) & WPAD_BUTTON_A) != 0;
        if (pressed != active) {
            active = pressed;
            Paint(mode, pixels, active);
        }
    }
}
