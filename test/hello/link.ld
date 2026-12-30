/* The ESP32-S3's SRAM1 as instruction memory; the test has all of it there. */
ENTRY(_start)
SECTIONS
{
	. = DEFINED(START) ? START : 0x40378000;
	.text : { *(.text.entry.literal .literal .literal.*) *(.text.entry) *(.text*) }
	.rodata : { *(.rodata*) }
	/DISCARD/ : { *(.xtensa.info) *(.xt.*) *(.comment) }
}
