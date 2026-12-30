/*
 * The end of the test programs: a line of hexadecimal words for each result,
 * from "results", which has 256 bytes for each, and the word "end".
 *
 * With UART0_IS_REAL the UART is the board's: it takes only whole words, and
 * its queue may be full. It runs as fast as it can.
 */
	.macro	put character
#ifdef UART0_IS_REAL
.Lwait\@:
	l32i	a12, a2, 0x1c		/* UART_STATUS */
	extui	a12, a12, 22, 4		/* 64 characters or more wait */
	bnez	a12, .Lwait\@
	s32i	\character, a2, 0
#else
	s8i	\character, a2, 0
#endif
	.endm

	.section .text
	.literal_position
	.global print
	.align 4
print:
	movi	a2, 0x60000000		/* the FIFO of UART0 */
#ifdef UART0_IS_REAL
	movi	a3, 1
	s32i	a3, a2, 0x14		/* UART_CLKDIV */
#endif
	movi	a3, results
	movi	a4, blocks
	l32i	a4, a4, 0
	movi	a11, 10
.Lline:
	mov.n	a5, a3
	movi	a6, words
	l32i	a6, a6, 0
.Lword:
	l32i	a7, a5, 0
	movi	a8, 28
.Ldigit:
	ssr	a8
	srl	a9, a7
	extui	a9, a9, 0, 4
	movi	a10, '0'
	blt	a9, a11, .Lput
	movi	a10, 'a' - 10
.Lput:
	add	a10, a10, a9
	put	a10
	addi	a8, a8, -4
	bgez	a8, .Ldigit
	addi	a5, a5, 4
	addi	a6, a6, -1
	movi	a10, ' '
	movi	a9, '\n'
	moveqz	a10, a9, a6
	put	a10
	bnez	a6, .Lword
	addmi	a3, a3, 256
	addi	a4, a4, -1
	bnez	a4, .Lline
	movi	a10, 'e'
	put	a10
	movi	a10, 'n'
	put	a10
	movi	a10, 'd'
	put	a10
	put	a11
	j	.
