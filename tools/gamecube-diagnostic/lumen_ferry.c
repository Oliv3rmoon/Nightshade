// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
// Original GameCube homebrew diagnostic. It generates every pixel.
#include <gccore.h>
#include <ogc/color.h>
#include <stdbool.h>

static void Paint(GXRModeObj *mode, volatile u32 *pixels, bool active) {
    for (unsigned y = 0; y < mode->xfbHeight; ++y) {
        for (unsigned x = 0; x < mode->fbWidth / 2; ++x) {
            const bool window = x > mode->fbWidth / 8 && x < 3 * mode->fbWidth / 8 &&
                                y > mode->xfbHeight / 5 && y < 4 * mode->xfbHeight / 5;
            const u32 water = y < mode->xfbHeight / 2 ? COLOR_BLUE : COLOR_GREEN;
            const u32 route = y < mode->xfbHeight / 2 ? COLOR_WHITE : COLOR_RED;
            *pixels++ = window ? (active ? COLOR_GREEN : route) : water;
        }
    }
}

int main(void) {
    VIDEO_Init();
    PAD_Init();
    GXRModeObj *mode = VIDEO_GetPreferredMode(NULL);
    volatile u32 *pixels = MEM_K0_TO_K1(SYS_AllocateFramebuffer(mode));
    VIDEO_Configure(mode);
    Paint(mode, pixels, false);
    VIDEO_SetNextFramebuffer((void *)pixels);
    VIDEO_SetBlack(FALSE);
    VIDEO_Flush();
    VIDEO_WaitVSync();
    if (mode->viTVMode & VI_NON_INTERLACE) VIDEO_WaitVSync();

    bool active = false;
    for (;;) {
        VIDEO_WaitVSync();
        PAD_ScanPads();
        const bool pressed = (PAD_ButtonsHeld(0) & PAD_BUTTON_A) != 0;
        if (pressed != active) {
            active = pressed;
            Paint(mode, pixels, active);
        }
    }
}
