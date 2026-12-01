/* SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Original ARMv4T diagnostic: gradient framebuffer, square-wave audio,
 * controller state in work/save RAM, and a persistent boot counter.
 * No commercial cartridge, logo or firmware data is included.
 */
.syntax unified
.arm
.section .text
.global _start
_start:
    b boot
    .org 0xa0
    .ascii "NIGHTSHADE  "
    .org 0xb2
    .byte 0x96
    .org 0xc0
boot:
    ldr sp, =0x03007f00
    ldr r0, =0x04000000
    ldr r1, =0x0403
    strh r1, [r0]
    ldr r2, =0x06000000
    mov r3, #0
    ldr r4, =38400
paint:
    and r1, r3, #31
    orr r1, r1, #0x3e0
    strh r1, [r2], #2
    add r3, r3, #1
    cmp r3, r4
    blo paint
    mov r1, #0x80
    strh r1, [r0, #0x84]
    ldr r1, =0x1177
    strh r1, [r0, #0x80]
    mov r1, #2
    strh r1, [r0, #0x82]
    mov r1, #0
    strh r1, [r0, #0x60]
    ldr r1, =0xf080
    strh r1, [r0, #0x62]
    ldr r1, =0x8700
    strh r1, [r0, #0x64]
    ldr r5, =0x0e000000
    ldrb r6, [r5]
    add r6, r6, #1
    strb r6, [r5]
    ldr r0, =0x04000130
    ldr r4, =0x02000000
poll:
    ldrh r1, [r0]
    strb r1, [r5, #1]
    strh r1, [r4]
    b poll
    .ltorg
    .org 0x200
    .asciz "SRAM_V113"
