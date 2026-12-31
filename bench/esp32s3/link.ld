/* Copyright 2026 Hakoniwa Laboratory
 * SPDX-License-Identifier: MIT
 *
 * SRAM 1: 0x40380000 on the instruction bus is 0x3fc90000 on the data bus.
 * Keep clear of the ROM's work area at the top of SRAM.
 */
ENTRY(_start)
SECTIONS
{
	.text 0x40380000 : { *(.text.entry) *(.literal .literal.* .text .text.*) }
	.data 0x3fc98000 : { *(.rodata .rodata.* .data .data.*) }
	.bss (NOLOAD) : {
		. = ALIGN(4);
		bss_start = .;
		*(.bss .bss.* COMMON)
		. = ALIGN(4);
		bss_end = .;
	}
	/DISCARD/ : { *(.xtensa.info) *(.xt.*) *(.comment) }
}
ASSERT(SIZEOF(.text) <= 0x8000, "code overlaps data")
ASSERT(bss_end <= 0x3fca0000, "data outside reserved SRAM")
