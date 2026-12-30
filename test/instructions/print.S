/*
 * The end of the test programs: a line of hexadecimal words for each result,
 * from "results", which has 256 bytes for each, and the word "end".
 */
	.section .text
	.literal_position
	.global print
	.align 4
print:
	movi	a2, 0x60000000		/* the FIFO of UART0 */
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
	s8i	a10, a2, 0
	addi	a8, a8, -4
	bgez	a8, .Ldigit
	addi	a5, a5, 4
	addi	a6, a6, -1
	movi	a10, ' '
	movi	a9, '\n'
	moveqz	a10, a9, a6
	s8i	a10, a2, 0
	bnez	a6, .Lword
	addmi	a3, a3, 256
	addi	a4, a4, -1
	bnez	a4, .Lline
	movi	a10, 'e'
	s8i	a10, a2, 0
	movi	a10, 'n'
	s8i	a10, a2, 0
	movi	a10, 'd'
	s8i	a10, a2, 0
	s8i	a11, a2, 0
	j	.
