# SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
# SPDX-License-Identifier: GPL-3.0-or-later

    .section .ppu_rodata,"a"
    .balign 8
    .globl _start
_start:
    /* The PPU loader reads a 32-bit code address and TOC address. */
    .long .Lstart
    .long 0
.Ltoc:
    .quad .TOC.@tocbase

    .text
    .balign 4
.Lstart:
    /* Set up the compiler's TOC and stack frame before calling C. */
    lis 2, .Ltoc@ha
    ld 2, .Ltoc@l(2)
    stdu 1, -112(1)
    bl main
    nop
    /* LV2 process exit takes main's status in r3. */
    li 11, 3
    sc
    trap
