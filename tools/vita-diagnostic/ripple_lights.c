// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#include <psp2/ctrl.h>
#include <psp2/display.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/sysmem.h>
#include <stdint.h>

static void paint(uint32_t *pixels, int pressed) {
    for (unsigned y = 0; y < 544; ++y) {
        for (unsigned x = 0; x < 960; ++x) {
            const int top_left = x < 480 && y < 272;
            pixels[y * 960 + x] = pressed && top_left ? 0xff20b8ef :
                top_left ? 0xffbd581e : ((x / 80 + y / 68) % 2) ? 0xff25406a : 0xff653214;
        }
    }
}

int main(void) {
    const SceUID block = sceKernelAllocMemBlock("Ripple Lights", SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW, 0x200000, 0);
    if (block < 0) sceKernelExitProcess(1);
    uint32_t *pixels = 0;
    if (sceKernelGetMemBlockBase(block, (void **)&pixels) < 0) sceKernelExitProcess(2);
    const SceDisplayFrameBuf screen = {sizeof(screen), pixels, 960, SCE_DISPLAY_PIXELFORMAT_A8B8G8R8, 960, 544};
    paint(pixels, 0);
    if (sceDisplaySetFrameBuf(&screen, SCE_DISPLAY_SETBUF_NEXTFRAME) < 0) sceKernelExitProcess(3);
    sceCtrlSetSamplingMode(SCE_CTRL_MODE_ANALOG);
    int previous = 0;
    for (unsigned frame = 0; frame < 240; ++frame) {
        SceCtrlData pad = {0};
        sceCtrlPeekBufferPositive(0, &pad, 1);
        const int pressed = (pad.buttons & SCE_CTRL_CROSS) != 0;
        if (pressed != previous) {
            paint(pixels, pressed);
            previous = pressed;
            sceDisplaySetFrameBuf(&screen, SCE_DISPLAY_SETBUF_NEXTFRAME);
        }
        sceDisplayWaitVblankStart();
    }
    sceKernelExitProcess(0);
    return 0;
}
