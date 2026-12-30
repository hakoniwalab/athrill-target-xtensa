/* The ROM jumps here from its own program: the stack and the handlers of the register window are the ROM's. */
	.section .text.entry, "ax"
	.global	_start
	.align	4
_start:
	entry	a1, 32
	call8	main
1:	j	1b
