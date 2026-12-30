/*
 * The start of a C program, and the handlers of the register window.
 *
 * What the handlers have to do follows from the calling convention: a
 * function's a0 to a3 are saved in the 16 bytes below the stack pointer of the
 * function it calls; a4 to a7 (call8), and a4 to a11 (call12), are at the end
 * of its own stack frame, below the 16 bytes of its caller. A handler finds
 * the called function's registers behind those of the window that it saves.
 */
	.section .vectors, "ax"
	.org 0x000			/* overflow after call4: the next stack pointer is a5 */
	s32e	a0, a5, -16
	s32e	a1, a5, -12
	s32e	a2, a5, -8
	s32e	a3, a5, -4
	rfwo

	.org 0x040			/* underflow */
underflow4:
	l32e	a3, a5, -4
	l32e	a2, a5, -8
	l32e	a1, a5, -12
	l32e	a0, a5, -16
	rfwu

	.org 0x080			/* overflow after call8: a9 */
	s32e	a0, a9, -16
	l32e	a0, a1, -12		/* the stack pointer of the caller */
	s32e	a1, a9, -12
	s32e	a2, a9, -8
	s32e	a3, a9, -4
	s32e	a7, a0, -20
	s32e	a6, a0, -24
	s32e	a5, a0, -28
	s32e	a4, a0, -32
	rfwo

	.org 0x0c0
underflow8:
	l32e	a1, a9, -12
	l32e	a0, a9, -16
	l32e	a7, a1, -12		/* for a moment: the stack pointer of the caller */
	l32e	a2, a9, -8
	l32e	a3, a9, -4
	l32e	a4, a7, -32
	l32e	a5, a7, -28
	l32e	a6, a7, -24
	l32e	a7, a7, -20
	rfwu

	.org 0x100			/* overflow after call12: a13 */
	s32e	a0, a13, -16
	l32e	a0, a1, -12
	s32e	a1, a13, -12
	s32e	a2, a13, -8
	s32e	a3, a13, -4
	s32e	a11, a0, -20
	s32e	a10, a0, -24
	s32e	a9, a0, -28
	s32e	a8, a0, -32
	s32e	a7, a0, -36
	s32e	a6, a0, -40
	s32e	a5, a0, -44
	s32e	a4, a0, -48
	rfwo

	.org 0x140
underflow12:
	l32e	a1, a13, -12
	l32e	a0, a13, -16
	l32e	a11, a1, -12
	l32e	a2, a13, -8
	l32e	a3, a13, -4
	l32e	a4, a11, -48
	l32e	a5, a11, -44
	l32e	a6, a11, -40
	l32e	a7, a11, -36
	l32e	a8, a11, -32
	l32e	a9, a11, -28
	l32e	a10, a11, -24
	l32e	a11, a11, -20
	rfwu

#ifdef INTERRUPTS
#include "interrupts.S"
#endif
#ifdef HANDLERS		/* of another test */
#include HANDLERS
#endif

	.section .text.entry, "ax"
	.global _start
_start:
	j	start

	.section .text
	.literal_position
	.align 4
start:
	movi	a2, 0
	wsr.windowbase	a2
	rsync
	movi	a2, 1
	wsr.windowstart	a2
	movi	a0, 0			/* no caller */
	movi	a1, stack_end - 128
	movi	a2, stack_end		/* the handlers look for the frame of the caller here */
	addi	a3, a1, -16
	s32i	a2, a3, 4
#ifdef CORE1_STACK_END
	rsr.prid	a3
	bbci.l	a3, 1, .Lcore0		/* 0xcdcd and 0xabab differ in bit 1 */
	movi	a2, CORE1_STACK_END
	addi	a1, a2, -128
	addi	a3, a1, -16
	s32i	a2, a3, 4
	movi	a2, 0x4000f
	wsr.ps	a2
	rsync
	movi	a4, 0x600c0004		/* SYSTEM_CORE_1_CONTROL_1: where core 0 has written what to call */
	l32i	a4, a4, 0
	callx8	a4
.Lcore0:
#endif
	movi	a2, 0x4000f		/* window exceptions, no interrupts */
	wsr.ps	a2
	rsync
	call8	main
	.global	finished
finished:
	movi	a2, print
	jx	a2

/* uint32_t call_with_4(function, value): the same through each size of call */
	.align 4
	.global call_with_4
call_with_4:
	entry	a1, 32
	mov.n	a6, a3
	callx4	a2
	mov.n	a2, a6
	retw.n

	.align 4
	.global call_with_12
call_with_12:
	entry	a1, 48
	mov.n	a14, a3
	callx12	a2
	mov.n	a2, a14
	retw

	.section .bss
	.align 16
	.space	32768
	.global	stack_end
stack_end:
