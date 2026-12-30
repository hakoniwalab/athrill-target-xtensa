/*
 * The first program: text through the FIFO of UART0, then a loop for ever.
 * It has only instructions that src/cpu/exec/xtensa_exec.c began with.
 */
	.section .text.entry, "ax"
	.literal_position
	.literal uart_fifo, 0x60000000
	.literal text_address, text
	.globl _start
	.align 4
_start:
	l32r	a2, uart_fifo
	l32r	a3, text_address
.Lnext:
	l8ui	a4, a3, 0
	beqz	a4, .Lend
	s8i	a4, a2, 0
	addi	a3, a3, 1
	j	.Lnext
.Lend:
	nop
	j	.

	.section .rodata, "a"
text:
	.asciz "hello from Xtensa LX7\nend\n"
