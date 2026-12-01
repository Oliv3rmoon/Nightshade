// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
// Original PS2 homebrew diagnostic using PS2SDK and gsKit.
#include <dmaKit.h>
#include <gsKit.h>
#include <libpad.h>
#include <loadfile.h>
#include <sifrpc.h>
#include <stdbool.h>

_Alignas(64) static char pad_buffer[256];

static bool Pressed(void) {
    const int state = padGetState(0, 0);
    struct padButtonStatus buttons;
    return (state == PAD_STATE_STABLE || state == PAD_STATE_FINDCTP1) &&
           padRead(0, 0, &buttons) && !(buttons.btns & PAD_CROSS);
}

static void Draw(GSGLOBAL *screen, bool active) {
    const u64 night = GS_SETREG_RGBAQ(15, 26, 55, 0x80, 0);
    const u64 quay = GS_SETREG_RGBAQ(29, 114, 172, 0x80, 0);
    const u64 signal = GS_SETREG_RGBAQ(32, 204, 109, 0x80, 0);
    const u64 lamps = GS_SETREG_RGBAQ(240, 144, 35, 0x80, 0);
    gsKit_clear(screen, night);
    gsKit_prim_sprite(screen, 124, 80, 516, 368, 0, active ? signal : quay);
    for (unsigned lamp = 0; lamp < 7; ++lamp) {
        const float left = 118.0f + 64.0f * lamp;
        gsKit_prim_sprite(screen, left, 32, left + 20, 49, 0, lamps);
    }
    gsKit_queue_exec(screen);
    gsKit_sync_flip(screen);
}

int main(void) {
    GSGLOBAL *screen = gsKit_init_global();
    screen->Mode = GS_MODE_NTSC;
    screen->Width = 640;
    screen->Height = 448;
    screen->PSM = GS_PSM_CT24;
    screen->ZBuffering = GS_SETTING_OFF;
    dmaKit_init(D_CTRL_RELE_OFF, D_CTRL_MFD_OFF, D_CTRL_STS_UNSPEC,
                D_CTRL_STD_OFF, D_CTRL_RCYC_8, 1 << DMA_CHANNEL_GIF);
    dmaKit_chan_init(DMA_CHANNEL_GIF);
    gsKit_init_screen(screen);
    Draw(screen, false);

    SifInitRpc(0);
    const bool pads = SifLoadModule("rom0:XSIO2MAN", 0, NULL) >= 0 &&
                      SifLoadModule("rom0:XPADMAN", 0, NULL) >= 0 &&
                      padInit(0) && padPortOpen(0, 0, pad_buffer);
    for (;;) {
        Draw(screen, pads && Pressed());
    }
}
