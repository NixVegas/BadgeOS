/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * One loadable image at WORKER_VECTOR: zero for the little core, which runs wherever
 * the boot firmware holds it, or the board's vector for the big core.
 */
#include "layout.h"

ENTRY(_start)
SECTIONS {
	. = WORKER_VECTOR;
	.text : { KEEP(*(.text.entry)) *(.text .text.*) }
	.rodata : { *(.rodata .rodata.*) }
	. = ALIGN(64);
	.resource_table : { KEEP(*(.resource_table)) }
	.data : { *(.data .data.*) }
	. = ALIGN(8);
	.bss : { __bss_start = .; *(.bss .bss.*) *(COMMON) . = ALIGN(8); __bss_end = .; }
	/* The stack takes the rest of the program's part of the region. */
	stack_top = WORKER_VECTOR + SG2K_CONFIG;
	ASSERT(. + 4096 <= stack_top, "the program leaves less than 4 KiB of stack")
}
