// SPDX-License-Identifier: GPL-3.0-or-later
// One iQue Player controller poll. All addresses are uncached.
    .set noreorder
    .text
    .globl controller_poll
controller_poll:
    lui   $s0, 0xa000
    ori   $s0, $s0, 0x2000       // One 32-byte Joybus block in RDRAM
    lui   $s1, 0xa480            // Serial Interface
    lui   $t0, 0xff01
    ori   $t0, $t0, 0x0401       // Valid, transmit 1, receive 4, controller poll
    sw    $t0, 0($s0)
    sw    $zero, 4($s0)
    sw    $zero, 8($s0)
    sw    $zero, 12($s0)
    sw    $zero, 16($s0)
    sw    $zero, 20($s0)
    sw    $zero, 24($s0)
    sw    $zero, 28($s0)
    ori   $t0, $zero, 0x2000
    sw    $t0, 0($s1)            // SI DMA RDRAM address
    sw    $zero, 16($s1)         // Submit controller request
1:
    lw    $t0, 24($s1)
    andi  $t0, $t0, 1
    bnez  $t0, 1b
     nop
    sw    $zero, 4($s1)          // Receive controller reply
2:
    lw    $t0, 24($s1)
    andi  $t0, $t0, 1
    bnez  $t0, 2b
     nop
    lw    $t0, 0($s0)
    lw    $t1, 4($s0)
    sw    $t0, 0x100($s0)        // Completion record holds the reply header
    sw    $t1, 0x104($s0)        // And the guest-observed buttons and axes
    addiu $t0, $zero, 1
    sw    $t0, 0x108($s0)
3:
    b     3b
     nop
