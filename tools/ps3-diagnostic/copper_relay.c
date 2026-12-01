// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
// Original PS3 PPU diagnostic built as a plain ELF with PSL1GHT.
#include <sys/process.h>
#include <sys/tty.h>

SYS_PROCESS_PARAM(1001, 64 * 1024);

int main(void) {
    static const char marker[] = "Copper Relay: PPU process and TTY are responding.\n";
    u32 written = 0;
    if (!sysProcessGetPid()) {
        return 1;
    }
    if (sysTtyWrite(0, marker, sizeof(marker) - 1, &written)) {
        return 2;
    }
    return written == sizeof(marker) - 1 ? 0 : 3;
}
