/*
 * Both cores start here. Each runs its copy of test/window, whose end is
 * go_on, and then cores.c, with the interrupts of the copy.
 */
	.section .text.entry, "ax"
	.global _start
_start:
	j	start

	.section .text
	.literal_position
	.align 4
start:
	rsr.prid	a2
	bbsi.l	a2, 1, core1		/* 0xcdcd and 0xabab differ in bit 1 */
#ifdef CORE1_IS_OFF
	/* On the chip core 0 starts core 1: SYSTEM_CORE_1_CONTROL_0, its clock on and no reset */
	movi	a2, 0x600c0000
	movi	a3, 2
	memw
	s32i	a3, a2, 0
#endif
	movi	a2, vectors0
	wsr.vecbase	a2
	movi	a2, core0__start
	jx	a2
core1:
	movi	a2, vectors1
	wsr.vecbase	a2
	movi	a2, core1__start
	jx	a2

	.align	4
	.global go_on
go_on:					/* on the stack of the copy, in main's window */
	rsr.prid	a10
	call8	main
	rsr.prid	a2
	bbsi.l	a2, 1, .		/* core 1 ends here */
	movi	a2, finished
	jx	a2

	.align	4
	.global	finished
finished:
	movi	a2, print
	jx	a2
