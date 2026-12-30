/*
 * One handler for the interrupts of all levels. It notes the level, INTERRUPT
 * and PS at its first entry, counts the entries, and takes the source away at
 * the entry number lower_at. It always writes INTCLEAR.
 */
#define FROM_CPU_0 0x600c0030

	.macro	vector offset, level
	.org	\offset
	wsr.excsave\level	a0
	j	level\level
	.endm

	.section .vectors, "ax"
	vector	0x180, 2
	vector	0x1c0, 3
	vector	0x200, 4
	vector	0x240, 5
	vector	0x280, 6
	vector	0x2c0, 7
	vector	0x300, 1
	.org	0x340
	wsr.excsave1	a0
	j	level1

	.section .text
	.literal_position

	.macro	handler level
	.align	4
level\level:
	movi	a0, saved + (16 * \level)
	s32i	a2, a0, 0
	s32i	a3, a0, 4
	s32i	a4, a0, 8
	movi	a2, seen
	l32i	a3, a2, 0
	addi	a3, a3, 1
	s32i	a3, a2, 0
	bnei	a3, 1, 1f
	movi	a4, \level
	s32i	a4, a2, 4
	rsr.interrupt	a4
	s32i	a4, a2, 8
	rsr.ps	a4
	s32i	a4, a2, 12
1:	l32i	a4, a2, 16
	bltu	a3, a4, 2f
	movi	a3, FROM_CPU_0
	movi	a4, 0
	s32i	a4, a3, 0
	memw
	l32i	a4, a3, 0		/* the write has arrived */
2:	movi	a3, -1
	wsr.intclear	a3
	rsync
	l32i	a2, a0, 0
	l32i	a3, a0, 4
	l32i	a4, a0, 8
	rsr.excsave\level	a0
	.if	\level > 1
	rfi	\level
	.else
	rfe
	.endif
	.endm

	.irp	number, 1, 2, 3, 4, 5, 6, 7
	handler	\number
	.endr

	.bss
	.align	4
	.global seen
seen:	.space	20	/* entries, level, INTERRUPT, PS, lower_at */
	.align	4
saved:	.space	128
