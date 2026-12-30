/*
 * The interrupt handler of test/board, the same for levels 1 to 3 and for both
 * cores. MISC0 has the address of the core's struct core (board.c). An
 * interrupt is counted; then a word is written to the address that takes the
 * source away; at the limit INTENABLE loses the interrupt. One without a limit
 * is that of the UART, which gets the next characters of the text.
 */
#define UART0 0x60000000
#define TEXT 0			/* struct core */
				/* 32 bytes for each level from 32 on: its registers */
#define LINES 128
#define COUNT 0			/* struct line */
#define ADDRESS 4
#define VALUE 8
#define LIMIT 12

	.macro	vector offset, level
	.org	\offset
	wsr.excsave\level	a0
	j	level\level
	.endm

	.section .vectors, "ax"
	vector	0x180, 2
	vector	0x1c0, 3
	vector	0x300, 1
	.org	0x340
	wsr.excsave1	a0
	j	level1
	.org	0x3c0
	j	.			/* a double exception */

	.section .text
	.literal_position

	.macro	handler level, mask
	.align	4
level\level:
	rsr.misc0	a0
	s32i	a2, a0, 32 * \level
	s32i	a3, a0, 32 * \level + 4
	s32i	a4, a0, 32 * \level + 8
	s32i	a5, a0, 32 * \level + 12
	s32i	a6, a0, 32 * \level + 16
	.if	\level == 1
	rsr.exccause	a2
	s32i	a2, a0, 4		/* struct core, for a look after another exception, which ends the test */
	rsr.epc1	a3
	s32i	a3, a0, 8
	rsr.excvaddr	a3
	s32i	a3, a0, 12
	bnei	a2, 4, .
	.endif
	rsr.interrupt	a2
	rsr.intenable	a3
	and	a2, a2, a3
	movi	a3, \mask
	and	a2, a2, a3
	beqz	a2, 9f
	neg	a3, a2
	and	a2, a2, a3		/* the lowest one */
	nsau	a3, a2
	movi	a4, 31
	sub	a3, a4, a3
	slli	a3, a3, 4
	add	a3, a3, a0
	addi	a3, a3, LINES - 64	/* addi reaches 127 */
	addi	a3, a3, 64
	l32i	a4, a3, COUNT
	addi	a4, a4, 1
	s32i	a4, a3, COUNT
	l32i	a5, a3, LIMIT
	beqz	a5, 3f
	bne	a4, a5, 1f
	rsr.intenable	a5
	xor	a5, a5, a2
	wsr.intenable	a5
	rsync
1:	l32i	a5, a3, ADDRESS
	beqz	a5, 9f
	l32i	a6, a3, VALUE
	s32i	a6, a5, 0
	memw
	l32i	a6, a5, 0		/* the write has arrived */
	j	9f

3:	movi	a3, UART0
	l32i	a4, a0, TEXT
4:	l32i	a5, a3, 0x1c		/* UART_STATUS */
	extui	a5, a5, 21, 5		/* 32 characters wait: enough for now */
	bnez	a5, 6f
	l8ui	a5, a4, 0
	beqz	a5, 5f
	s32i	a5, a3, 0
	addi	a4, a4, 1
	j	4b
5:	s32i	a5, a3, 0x0c		/* UART_INT_ENA: the text is over */
	movi	a4, 0
6:	s32i	a4, a0, TEXT
	movi	a5, 2
	s32i	a5, a3, 0x10		/* UART_INT_CLR: UART_TXFIFO_EMPTY_INT */
	memw
	l32i	a5, a3, 0x0c
9:	rsr.misc0	a0
	l32i	a2, a0, 32 * \level
	l32i	a3, a0, 32 * \level + 4
	l32i	a4, a0, 32 * \level + 8
	l32i	a5, a0, 32 * \level + 12
	l32i	a6, a0, 32 * \level + 16
	rsr.excsave\level	a0
	.if	\level == 1
	rfe
	.else
	rfi	\level
	.endif
	.endm

	handler	1, 0x000637ff
	handler	2, 0x00380000
	handler	3, 0x28c08800

	.align	4
	.global	print
print:					/* the end of core 0 */
	waiti	15
	j	print
