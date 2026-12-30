/*
 * test/instructions/link.ld for a program with constants of single bytes. The
 * chip reads those only over its data bus, which has the last 128 KiB of the
 * mask ROM at 0x3ff00000.
 */
ENTRY(_start)
SECTIONS
{
	.vectors 0x40000000 : { KEEP(*(.vectors)) }
	. = 0x40000400;
	.text : { *(.text.entry) *(.literal .literal.* .text .text.*) }
	.rodata 0x3ff00000 : { *(.rodata .rodata.*) }
	.bss 0x3fc90000 (NOLOAD) : { *(.bss .bss.* .data .data.* COMMON) }
	/DISCARD/ : { *(.xtensa.info) *(.xt.*) *(.comment) }
}
