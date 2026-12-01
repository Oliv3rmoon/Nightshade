/* SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Original DS diagnostic. Main CPU controls two backdrop colors, samples
 * buttons, counts VBlanks, and reads/writes a cartridge EEPROM boot counter.
 * ARM7 publishes touchscreen ADC values in shared main RAM.
 */
.syntax unified
.arm
.section .text
.global _start
    .word 0xe7ffdeff /* conventional unencrypted-cartridge marker, not executed */
_start:
    ldr sp, =0x020ef000
    ldr r8, =0x020ff000
    mov r0, #0
    str r0, [r8, #16]
    ldr r0, =0x04000304
    ldr r1, =0x820f
    strh r1, [r0]
    ldr r0, =0x04000000
    mov r1, #0x10000
    str r1, [r0]
    add r0, r0, #0x1000
    str r1, [r0]
    ldr r0, =0x05000000
    mov r1, #31
    strh r1, [r0]
    mov r1, #0x7c00
    add r0, r0, #0x400
    strh r1, [r0]
    /* Read EEPROM byte zero. */
    ldr r0, =0x04000204
    ldrh r1, [r0]
    bic r1, r1, #0x800 /* assign the cartridge bus to ARM9 */
    strh r1, [r0]
    ldr r9, =0x040001a0
    ldr r1, =0xa040
    strh r1, [r9]
    mov r0, #3
    bl cart_byte
    mov r0, #0
    bl cart_byte
    mov r0, #0
    bl cart_byte
    ldr r1, =0xa000
    strh r1, [r9]
    mov r0, #0
    bl cart_byte
    cmp r0, #255
    moveq r0, #0
    add r10, r0, #1
    and r10, r10, #255
    str r10, [r8, #20]
    /* Write-enable is a separate chip-select transaction. */
    mov r0, #6
    bl cart_byte
    ldr r1, =0xa040
    strh r1, [r9]
    mov r0, #2
    bl cart_byte
    mov r0, #0
    bl cart_byte
    mov r0, #0
    bl cart_byte
    ldr r1, =0xa000
    strh r1, [r9]
    mov r0, r10
    bl cart_byte
frame:
    ldr r0, =0x04000006
wait_visible:
    ldrh r1, [r0]
    cmp r1, #192
    bge wait_visible
wait_blank:
    ldrh r1, [r0]
    cmp r1, #192
    blt wait_blank
    ldr r1, [r8, #16]
    add r1, r1, #1
    str r1, [r8, #16]
    ldr r0, =0x04000130
    ldrh r1, [r0]
    mvn r1, r1
    ldr r2, =0x3ff
    and r1, r1, r2
    str r1, [r8, #12]
    tst r1, #1
    moveq r2, #31
    movne r2, #0x3e0
    ldr r0, =0x05000000
    strh r2, [r0]
    ldr r1, [r8]
    cmp r1, #0
    moveq r2, #0x7c00
    beq paint_bottom
    ldr r2, [r8, #4]
    mov r2, r2, lsr #7
    and r2, r2, #31
    ldr r3, [r8, #8]
    mov r3, r3, lsr #7
    and r3, r3, #31
    orr r2, r2, r3, lsl #5
paint_bottom:
    add r0, r0, #0x400
    strh r2, [r0]
    b frame
cart_byte:
    strb r0, [r9, #2]
cart_wait:
    ldrh r1, [r9]
    tst r1, #0x80
    bne cart_wait
    ldrb r0, [r9, #2]
    bx lr
.ltorg
