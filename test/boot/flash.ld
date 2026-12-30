/* What stays in the flash. Its place in the window of either bus is its place in the flash: tools/esp32s3_image.py. */
SECTIONS
{
	.irom 0x42002000 : { *(.flash.literal .flash.text) }
	.irom1 0x42003000 : { *(.flash.one) }
	.irom2 0x42013000 : { *(.flash.two) }
	.drom 0x3c00fe00 : { *(.flash.rodata) }		/* on two pages */
}
INSERT AFTER .bss;
