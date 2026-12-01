// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#include <psp2/display.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/touch.h>
#include <stdint.h>

enum { Width = 960, Height = 544 };
static const uint32_t idle_color = 0xffa97122;

static int has_corners(const SceTouchData *touch, int top, int bottom) {
    return touch->reportNum == 2 && touch->report[0].id != touch->report[1].id &&
        touch->report[0].x == 0 && touch->report[0].y == top &&
        touch->report[1].x == 1919 && touch->report[1].y == bottom;
}

static void paint(uint32_t *pixels, uint32_t color) {
    for (unsigned y = 0; y < Height; ++y)
        for (unsigned x = 0; x < Width; ++x)
            pixels[y * Width + x] = x < Width / 2 ? color : 0xff31262c;
}

int main(void) {
    const SceUID block = sceKernelAllocMemBlock("Touch Constellation", SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW,
                                                0x200000, 0);
    uint32_t *pixels = 0;
    if (block < 0 || sceKernelGetMemBlockBase(block, (void **)&pixels) < 0) sceKernelExitProcess(1);
    const SceDisplayFrameBuf screen = {sizeof(screen), pixels, Width, SCE_DISPLAY_PIXELFORMAT_A8B8G8R8, Width, Height};
    paint(pixels, idle_color);
    if (sceDisplaySetFrameBuf(&screen, SCE_DISPLAY_SETBUF_NEXTFRAME) < 0) sceKernelExitProcess(2);
    if (sceTouchSetSamplingState(SCE_TOUCH_PORT_FRONT, SCE_TOUCH_SAMPLING_STATE_START) < 0 ||
        sceTouchSetSamplingState(SCE_TOUCH_PORT_BACK, SCE_TOUCH_SAMPLING_STATE_START) < 0) sceKernelExitProcess(3);

    SceTouchData front = {0}, rear = {0};
    uint32_t previous = idle_color;
    for (unsigned frame = 0; frame < 240; ++frame) {
        if (sceTouchPeek(SCE_TOUCH_PORT_FRONT, &front, 1) < 0 ||
            sceTouchPeek(SCE_TOUCH_PORT_BACK, &rear, 1) < 0) sceKernelExitProcess(4);
        uint32_t color = idle_color;
        if (has_corners(&front, 0, 1087) && !rear.reportNum) color = 0xff3dbfe8;
        else if (has_corners(&rear, 108, 889) && !front.reportNum) color = 0xffa64eda;
        else if (front.reportNum || rear.reportNum) color = 0xff2626b5;
        if (color != previous) {
            paint(pixels, color);
            if (sceDisplaySetFrameBuf(&screen, SCE_DISPLAY_SETBUF_NEXTFRAME) < 0) sceKernelExitProcess(5);
            previous = color;
        }
        sceDisplayWaitVblankStart();
    }
    sceKernelExitProcess(0);
    return 0;
}
