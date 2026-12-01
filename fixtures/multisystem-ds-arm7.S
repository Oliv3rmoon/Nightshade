/* SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Original ARM7 code: PSG square-wave audio and actual touchscreen SPI ADC.
 */
.syntax unified
.arm
.section .text
.global _start
_start:
    ldr sp, =0x0380ff00
    ldr r8, =0x020ff000
    ldr r9, =0x040001c0
    ldr r0, =0x04000304
    mov r1, #1
    strh r1, [r0]
    ldr r0, =0x04000500
    ldr r1, =0x807f
    strh r1, [r0]
    mov r1, #0x200
    strh r1, [r0, #4]
    ldr r0, =0x04000480
    ldr r1, =0xf800
    strh r1, [r0, #8]
    ldr r1, =0xe340007f
    str r1, [r0]
touch_loop:
    ldr r0, =0x04000136
    ldrh r1, [r0]
    tst r1, #0x40
    moveq r1, #1
    movne r1, #0
    str r1, [r8]
    mov r0, #0xd0
    bl adc
    str r0, [r8, #4]
    mov r0, #0x90
    bl adc
    str r0, [r8, #8]
    b touch_loop
adc:
    push {r4, lr}
    ldr r1, =0x8a01
    strh r1, [r9]
    bl spi_byte
    mov r0, #0
    bl spi_byte
    mov r4, r0, lsl #5
    ldr r1, =0x8201
    strh r1, [r9]
    mov r0, #0
    bl spi_byte
    orr r0, r4, r0, lsr #3
    pop {r4, pc}
spi_byte:
    strb r0, [r9, #2]
spi_wait:
    ldrh r1, [r9]
    tst r1, #0x80
    bne spi_wait
    ldrb r0, [r9, #2]
    bx lr
.ltorg
