/* SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon */
/* SPDX-License-Identifier: GPL-3.0-or-later */
OUTPUT_ARCH(mips)
ENTRY(_start)

PHDRS {
    code PT_LOAD FLAGS(5);
    data PT_LOAD FLAGS(6);
}

SECTIONS {
    . = 0x08900000;
    .text : { *(.text.entry) *(.text .text.*) } :code
    .rodata.sceModuleInfo : { KEEP(*(.rodata.sceModuleInfo)) } :code
    .rodata : { *(.rodata .rodata.*) } :code
    .lib.stub : { KEEP(*(.lib.stub)) } :code
    .diagnostic 0x08904000 (NOLOAD) : { KEEP(*(.diagnostic)) } :data
    .data : { *(.data .data.* .sdata .sdata.* .got) } :data
    .bss (NOLOAD) : { *(.bss .bss.* .sbss .sbss.* COMMON) } :data
    /DISCARD/ : { *(.reginfo .MIPS.abiflags .pdr .comment .note.GNU-stack) }
}
