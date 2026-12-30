/*
 * Code and constants in the ESP32-S3's mask ROM, from the reset vector on;
 * results in its SRAM1. The window vectors, if a program has them, are at the
 * start of the ROM, where VECBASE is after a reset.
 */
ENTRY(_start)
SECTIONS
{
	.vectors 0x40000000 : { KEEP(*(.vectors)) }
	. = 0x40000400;
	.text : { *(.text.entry) *(.literal .literal.* .text .text.*) }
	.rodata : { *(.rodata .rodata.*) }
	.bss 0x3fc90000 (NOLOAD) : { *(.bss .bss.* .data .data.* COMMON) }
	/DISCARD/ : { *(.xtensa.info) *(.xt.*) *(.comment) }
}
