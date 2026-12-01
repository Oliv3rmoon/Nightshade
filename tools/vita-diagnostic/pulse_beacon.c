// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#include <psp2/audioout.h>
#include <psp2/ctrl.h>
#include <psp2/display.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/sysmem.h>
#include <stdint.h>

enum { Width = 960, Height = 544, AudioFrames = 128 };

static void paint(uint32_t *pixels, int pressed) {
    for (unsigned y = 0; y < Height; ++y)
        for (unsigned x = 0; x < Width; ++x)
            pixels[y * Width + x] = x < Width / 2 ?
                (pressed ? 0xff63d7ed : 0xffc5633b) : 0xff38333a;
}

static int play_audio(int port, unsigned *phase) {
    int16_t stereo[AudioFrames * 2];
    for (unsigned i = 0; i < AudioFrames; ++i) {
        stereo[i * 2] = -6000 + (int)*phase * 64;
        stereo[i * 2 + 1] = 6000 - (int)*phase * 32;
        // The waveform and output buffer have different periods, so a missing
        // or duplicated buffer breaks the sequence at the frontend.
        if (++*phase == 127) *phase = 0;
    }
    return sceAudioOutOutput(port, stereo) == AudioFrames;
}

int main(void) {
    const SceUID block = sceKernelAllocMemBlock("Pulse Beacon", SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW, 0x200000, 0);
    uint32_t *pixels = 0;
    if (block < 0 || sceKernelGetMemBlockBase(block, (void **)&pixels) < 0) sceKernelExitProcess(1);
    const SceDisplayFrameBuf screen = {sizeof(screen), pixels, Width, SCE_DISPLAY_PIXELFORMAT_A8B8G8R8, Width, Height};
    paint(pixels, 0);
    if (sceDisplaySetFrameBuf(&screen, SCE_DISPLAY_SETBUF_NEXTFRAME) < 0) sceKernelExitProcess(2);
    sceCtrlSetSamplingMode(SCE_CTRL_MODE_ANALOG);
    const int port = sceAudioOutOpenPort(SCE_AUDIO_OUT_PORT_TYPE_MAIN, AudioFrames, 48000, SCE_AUDIO_OUT_MODE_STEREO);
    if (port < 0) sceKernelExitProcess(3);
    unsigned phase = 0;
    // Fill beyond the frontend's ring capacity once to exercise backpressure.
    for (unsigned buffer = 0; buffer < 40; ++buffer)
        if (!play_audio(port, &phase)) sceKernelExitProcess(4);
    int previous = 0;
    for (unsigned frame = 0; frame < 240; ++frame) {
        SceCtrlData pad = {0};
        sceCtrlPeekBufferPositive(0, &pad, 1);
        const int pressed = (pad.buttons & SCE_CTRL_CROSS) != 0;
        if (pressed != previous) {
            paint(pixels, pressed);
            if (sceDisplaySetFrameBuf(&screen, SCE_DISPLAY_SETBUF_NEXTFRAME) < 0) sceKernelExitProcess(5);
            previous = pressed;
        }
        for (unsigned buffer = 0; buffer < 6; ++buffer)
            if (!play_audio(port, &phase)) sceKernelExitProcess(6);
        sceDisplayWaitVblankStart();
    }
    if (sceAudioOutReleasePort(port) < 0) sceKernelExitProcess(7);
    sceKernelExitProcess(0);
    return 0;
}
