/*
 * test/instructions/link.ld for two cores: each has its own copy of
 * test/window, with its vectors, and both go on in start.S.
 */
ENTRY(_start)
SECTIONS
{
	. = 0x40000400;
	.text : { *(.text.entry) *(.literal .literal.* .text .text.*) }
	.vectors0 ALIGN(0x400) : { KEEP(*(.vectors0)) }
	.vectors1 ALIGN(0x400) : { KEEP(*(.vectors1)) }
	.rodata : { *(.rodata .rodata.*) }
	.bss 0x3fc90000 (NOLOAD) : { *(.bss .bss.* .data .data.* COMMON) }
	/DISCARD/ : { *(.xtensa.info) *(.xt.*) *(.comment) }
}
