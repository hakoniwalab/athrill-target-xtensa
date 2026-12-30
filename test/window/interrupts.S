/*
 * Interrupts while the C program runs. Those of level 1 (timer 0) and level 3
 * (software, made by level 1) call C functions on the program's stack. That of
 * level 5 (timer 2) also comes while a window handler runs, and counts that.
 */
#ifndef LEVEL5_CLOCKS
#define LEVEL5_CLOCKS 193
#endif
#define SAVED 256	/* the registers are so far below the program's stack pointer */

	.macro	vector offset, level, target
	.org	\offset
	wsr.excsave\level	a0
	j	\target
	.endm

	.section .vectors, "ax"
	vector	0x1c0, 3, interrupt3
	vector	0x240, 5, interrupt5
	vector	0x340, 1, user

	.section .text
	.literal_position

	.macro	save_special name, offset
	rsr.\name	a2
	s32i	a2, a0, \offset
	.endm

	.macro	restore_special name, offset
	l32i	a2, a0, \offset
	wsr.\name	a2
	.endm

/* a0 to a3 stay in the window of the program; the others may be a caller's until its window is saved. */
	.macro	call_c level, function
	addmi	a0, a1, -SAVED
	s32i	a2, a0, 8
	s32i	a3, a0, 12
	save_special	excsave\level, 0
	save_special	epc1, 64
	save_special	ps, 68
	save_special	epc\level, 72
	save_special	sar, 80
	save_special	lbeg, 84
	save_special	lend, 88
	save_special	lcount, 92
	save_special	acclo, 96
	save_special	acchi, 100
	.if	\level > 1
	save_special	eps\level, 76
	.endif
	movi	a2, 0
	wsr.lcount	a2
	movi	a2, 0x40020 + \level
	wsr.ps	a2
	rsync
	.irp	number, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15
	s32i	a\number, a0, 4 * \number
	.endr
	call4	1f
	.irp	number, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15
	l32i	a\number, a0, 4 * \number
	.endr
	movi	a2, 0x40030 + \level
	wsr.ps	a2
	rsync
	.if	\level > 1
	restore_special	eps\level, 76
	.endif
	restore_special	acchi, 100
	restore_special	acclo, 96
	restore_special	lcount, 92
	restore_special	lend, 88
	restore_special	lbeg, 84
	restore_special	sar, 80
	restore_special	epc\level, 72
	restore_special	epc1, 64
	.if	\level == 1
	restore_special	ps, 68
	rsync
	.endif
	l32i	a2, a0, 8
	l32i	a3, a0, 12
	l32i	a0, a0, 0
	.if	\level > 1
	rfi	\level
	.else
	rfe
	.endif

	.align	4
1:	entry	a1, SAVED + 32
	call8	\function
	retw
	.endm

	.align	4
user:
	rsr.exccause	a0
	beqi	a0, 4, interrupt1
	beqi	a0, 5, alloca
	ill			/* no other exception is expected */

/*
 * movsp while the caller's registers are on the stack: bring them back as a
 * return would, with the same handlers; these go on with the movsp.
 */
	.align	4
alloca:
	movi	a0, frame1
	s32i	a2, a0, 0
	s32i	a3, a0, 4
	l32i	a2, a0, 8		/* alloca_count */
	addi	a2, a2, 1
	s32i	a2, a0, 8
	rsr.ps	a2
	movi	a3, 0xf00
	or	a2, a2, a3
	xor	a2, a2, a3
	rsr.windowbase	a3
	slli	a3, a3, 8
	or	a2, a2, a3
	wsr.ps	a2
	rsync
	l32i	a2, a0, 0
	rsr.excsave1	a3
	extui	a3, a3, 30, 2		/* the size of the call, from the return address */
	beqi	a3, 1, 1f
	beqi	a3, 2, 2f
	l32i	a3, a0, 4
	rsr.excsave1	a0
	rotw	-3
	j	underflow12
1:	l32i	a3, a0, 4
	rsr.excsave1	a0
	rotw	-1
	j	underflow4
2:	l32i	a3, a0, 4
	rsr.excsave1	a0
	rotw	-2
	j	underflow8

	.align	4
interrupt1:
	call_c	1, level1
	.align	4
interrupt3:
	call_c	3, level3

	.align	4
interrupt5:
	movi	a0, frame5
	s32i	a2, a0, 0
	s32i	a3, a0, 4
	l32i	a2, a0, 8		/* level5_count */
	addi	a2, a2, 1
	s32i	a2, a0, 8
	rsr.eps5	a2
	extui	a2, a2, 4, 1		/* PS.EXCM */
	l32i	a3, a0, 12
	add	a3, a3, a2
	s32i	a3, a0, 12
	rsr.ccount	a2
	movi	a3, LEVEL5_CLOCKS
	add	a2, a2, a3
	wsr.ccompare2	a2
	l32i	a2, a0, 0
	l32i	a3, a0, 4
	rsr.excsave5	a0
	rfi	5

	.section .bss
	.align 4
frame1:	.space 8
	.global	alloca_count
alloca_count:	.space 4
frame5:	.space 8
	.global	level5_count, level5_in_exception
level5_count:	.space 4
level5_in_exception:	.space 4
