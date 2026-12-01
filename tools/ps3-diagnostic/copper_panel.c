// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
// An original PPU-drawn signal panel for the stock PS3 host diagnostic.
#include <io/pad.h>
#include <rsx/rsx.h>
#include <sys/process.h>
#include <sys/systime.h>
#include <sys/tty.h>
#include <sysutil/video.h>

SYS_PROCESS_PARAM(1001, 64 * 1024);

enum { IO_BYTES = 1024 * 1024 };
static u8 command_memory[IO_BYTES] __attribute__((aligned(IO_BYTES)));

#define TRACE(message) do { \
    u32 written; \
    sysTtyWrite(0, "Copper Panel: " message "\n", sizeof("Copper Panel: " message "\n") - 1, &written); \
} while (0)

static void draw_panel(u32 *pixels, unsigned width, unsigned height, int pressed) {
    for (unsigned y = 0; y < height; ++y) {
        for (unsigned x = 0; x < width; ++x) {
            u32 color = 0xff1d2948;
            if (x > width / 8 && x < width * 7 / 8 && y > height / 6 && y < height * 5 / 6) {
                color = 0xff362c52;
            }
            if (x > width / 3 && x < width * 2 / 3 && y > height / 3 && y < height * 2 / 3) {
                color = pressed ? 0xff62e3b6 : 0xffe88742;
            }
            pixels[y * width + x] = color;
        }
    }
}

static int flip(gcmContextData *context, unsigned id) {
    gcmResetFlipStatus();
    if (gcmSetFlip(context, id)) {
        return 1;
    }
    rsxFlushBuffer(context);
    for (unsigned attempts = 0; attempts < 2000; ++attempts) {
        if (!gcmGetFlipStatus()) {
            return 0;
        }
        sysUsleep(1000);
    }
    return 1;
}

static int hold_panel(gcmContextData *context, unsigned id, unsigned frames) {
    for (unsigned frame = 0; frame < frames; ++frame) {
        if (flip(context, id)) {
            return 1;
        }
    }
    return 0;
}

int main(void) {
    TRACE("started");
    gcmContextData *context = 0;
    if (rsxInit(&context, 64 * 1024, sizeof(command_memory), command_memory)) {
        TRACE("RSX init failed");
        return 1;
    }
    TRACE("RSX initialized");

    videoState state;
    videoResolution size;
    if (videoGetState(VIDEO_PRIMARY, 0, &state) || videoGetResolution(state.displayMode.resolution, &size)) {
        TRACE("video mode query failed");
        return 2;
    }
    videoConfiguration video = { .resolution = state.displayMode.resolution, .format = VIDEO_BUFFER_FORMAT_XRGB,
                                 .aspect = state.displayMode.aspect, .pitch = size.width * sizeof(u32) };
    if (videoConfigure(VIDEO_PRIMARY, &video, 0, 0)) {
        TRACE("video configuration failed");
        return 3;
    }
    gcmSetFlipMode(GCM_FLIP_VSYNC);
    u32 *buffers[2];
    for (unsigned i = 0; i < 2; ++i) {
        u32 offset;
        buffers[i] = rsxMemalign(64, video.pitch * size.height);
        if (!buffers[i] || rsxAddressToOffset(buffers[i], &offset)
                || gcmSetDisplayBuffer(i, offset, video.pitch, size.width, size.height)) {
            TRACE("display buffer setup failed");
            return 4;
        }
        draw_panel(buffers[i], size.width, size.height, i != 0);
    }
    if (flip(context, 0)) {
        TRACE("first flip failed");
        return 5;
    }
    TRACE("amber presented");
    if (ioPadInit(1)) {
        TRACE("pad init failed");
        return 6;
    }
    TRACE("waiting for Cross");
    int displayed = 0;
    int seen_press = 0;
    for (unsigned attempts = 0; attempts < 12000; ++attempts) {
        padData pad;
        if (!ioPadGetData(0, &pad) && pad.len && displayed != (int)pad.BTN_CROSS) {
            displayed = pad.BTN_CROSS;
            if (flip(context, displayed)) {
                TRACE("input flip failed");
                return 7;
            }
            if (displayed) {
                TRACE("Cross down, mint presented");
                seen_press = 1;
                if (hold_panel(context, displayed, 180)) {
                    return 7;
                }
            } else if (seen_press) {
                TRACE("Cross up, amber presented");
                if (hold_panel(context, displayed, 60)) {
                    return 7;
                }
                ioPadEnd();
                return 0;
            }
        }
        if (flip(context, displayed)) {
            TRACE("refresh failed");
            return 7;
        }
    }
    ioPadEnd();
    TRACE("Cross timed out");
    return 8;
}
