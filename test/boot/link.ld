/* A program that the ROM loads from the flash: code and data in SRAM 1, which has 0x40380000 at 0x3fc90000, too. */
ENTRY(_start)
SECTIONS
{
	.text 0x40380000 : { *(.text.entry) *(.literal .text .literal.* .text.*) }
	.data 0x3fc98000 : { *(.rodata .rodata.* .data .data.*) }
	.bss (NOLOAD) : { *(.bss .bss.* COMMON) }
	/DISCARD/ : { *(.xtensa.info) *(.xt.*) *(.comment) }
}
