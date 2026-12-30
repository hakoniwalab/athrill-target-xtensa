/*
 * Exceptions and interrupts one after another. The handlers write down what
 * the processor tells them, one line of 16 words each:
 *   number of the case, vector, PS, EPC1, EPC and EPS of the level, EXCCAUSE,
 *   EXCVADDR, DEPC, INTERRUPT, INTENABLE, WINDOWBASE, WINDOWSTART,
 *   LCOUNT, a2 and a3 of the program
 * An exception goes on behind its instruction. An interrupt runs the action of
 * the case, which has to take its cause away.
 */
#ifdef DIFFERENCES
#define LINES 14
#else
#define LINES 94
#endif

	.macro	handler offset, level, target
	.org	\offset
	wsr.excsave\level	a0
	j	\target
	.endm

	.section .vectors, "ax"
	handler	0x180, 2, level2
	handler	0x1c0, 3, level3
	handler	0x200, 4, level4
	handler	0x240, 5, level5
	handler	0x280, 6, level6
	handler	0x2c0, 7, level7
	handler	0x300, 1, kernel
	handler	0x340, 1, user
	.org	0x3c0
	wsr.misc3	a0
	j	double

	.section .text.entry, "ax"
	.global _start
_start:
	j	start

	.section .text
	.literal_position
	.align 4

/* a0 is saved, and has the address of the frame of the handler */
	.macro	save
	s32i	a2, a0, 0
	s32i	a3, a0, 4
	s32i	a4, a0, 8
	s32i	a5, a0, 12
	s32i	a6, a0, 16
	mov.n	a6, a0
	.endm

	.macro	restore
	mov.n	a0, a6
	l32i	a2, a0, 0
	l32i	a3, a0, 4
	l32i	a4, a0, 8
	l32i	a5, a0, 12
	l32i	a6, a0, 16
	.endm

	.macro	record offset
	rsr.misc0	a2
	movi	a3, \offset
	s32i	a3, a2, 4
	.endm

	.macro	level_handler level, offset
	.align	4
level\level:
	movi	a0, frame + 32 * \level
	save
	record	\offset
	rsr.epc\level	a3
	s32i	a3, a2, 16
	rsr.eps\level	a3
	s32i	a3, a2, 20
	call0	common
	movi	a4, action
	l32i	a4, a4, 0
	movi	a5, \level
	callx0	a4
	restore
	rsr.excsave\level	a0
	rfi	\level
	.endm

	level_handler	2, 0x180
	level_handler	3, 0x1c0
	level_handler	4, 0x200
	level_handler	5, 0x240
	level_handler	6, 0x280
	level_handler	7, 0x2c0

	.align	4
kernel:
	movi	a0, frame + 32
	save
	record	0x300
	j	general
	.align	4
user:
	movi	a0, frame + 32
	save
	record	0x340
general:
	movi	a3, 0
	s32i	a3, a2, 16
	s32i	a3, a2, 20
	call0	common
	rsr.exccause	a3
	bnei	a3, 4, .Lskip		/* 4: an interrupt of level 1 */
	movi	a4, action
	l32i	a4, a4, 0
	movi	a5, 1
	callx0	a4
	j	.Lreturn
.Lskip:
	movi	a4, fault_action
	l32i	a4, a4, 0
	beqz	a4, .Lbehind
	callx0	a4
	j	.Lreturn
.Lbehind:
	rsr.epc1	a3
	call0	length
	add	a3, a3, a4
	wsr.epc1	a3
.Lreturn:
	restore
	rsr.excsave1	a0
	rfe

/* An exception in a handler */
	.align	4
double:
	movi	a0, frame
	save
	record	0x3c0
	movi	a3, 0
	s32i	a3, a2, 16
	s32i	a3, a2, 20
	call0	common
	rsr.depc	a3
	call0	length
	add	a3, a3, a4
	wsr.depc	a3
	restore
	rsr.misc3	a0
	rfde

/* a4: the length of the instruction at a3 */
	.align	4
length:
	extui	a5, a3, 0, 2
	sub	a4, a3, a5
	l32i	a4, a4, 0
	ssa8l	a5
	srl	a4, a4
	extui	a4, a4, 3, 1
	movi	a5, 3
	sub	a4, a5, a4
	ret

/* a2: the line; a0 stays the return address */
	.align	4
common:
	rsr.misc1	a3
	s32i	a3, a2, 0
	rsr.ps	a3
	s32i	a3, a2, 8
	rsr.epc1	a3
	s32i	a3, a2, 12
	rsr.exccause	a3
	s32i	a3, a2, 24
	rsr.excvaddr	a3
	s32i	a3, a2, 28
	rsr.depc	a3
	s32i	a3, a2, 32
	rsr.interrupt	a3
	s32i	a3, a2, 36
	rsr.intenable	a3
	s32i	a3, a2, 40
	rsr.windowbase	a3
	s32i	a3, a2, 44
	rsr.windowstart	a3
	s32i	a3, a2, 48
	rsr.lcount	a3
	s32i	a3, a2, 52
	l32i	a3, a6, 0
	s32i	a3, a2, 56
	l32i	a3, a6, 4
	s32i	a3, a2, 60
	addmi	a2, a2, 256
	wsr.misc0	a2
	ret

/* A line without an exception: a2 and a3 of the program */
	.align	4
note:
	wsr.excsave1	a0
	movi	a0, frame + 32
	save
	record	0
	movi	a3, 0
	s32i	a3, a2, 16
	s32i	a3, a2, 20
	call0	common
	restore
	rsr.excsave1	a0
	ret

	.macro	case number
	movi	a4, \number
	wsr.misc1	a4
	.endm

	.macro	stop_all_timers
	movi	a3, 0
	wsr.ccompare0	a3
	wsr.ccompare1	a3
	wsr.ccompare2	a3
	esync
	.endm

	.macro	on_interrupt name
	movi	a4, action
	movi	a5, \name
	s32i	a5, a4, 0
	.endm

	.macro	set_ps value
	movi	a4, \value
	wsr.ps	a4
	rsync
	.endm

/* Actions: a5 has the level; a2 to a5 are free */
	.align	4
clear_software:
	movi	a3, (1 << 7) | (1 << 29)
	wsr.intclear	a3
	ret

	.align	4
stop_timers:
	movi	a3, 0
	wsr.intenable	a3
	ret

/* Level 1 makes an interrupt of level 3, whose handler ends both */
	.align	4
nest:
	mov.n	a4, a0
	bnei	a5, 1, .Linner
	movi	a3, 1 << 29
	wsr.intset	a3
	rsync
	nop
	nop
	j	.Lnested
.Linner:
	movi	a3, 1 << 29
	wsr.intclear	a3
	jx	a4
.Lnested:
	movi	a3, 1 << 7
	wsr.intclear	a3
	jx	a4

/* A fault inside the handler of a fault */
	.align	4
fault_twice:
	mov.n	a4, a0
	movi	a3, 0
	quou	a5, a4, a3
	rsr.epc1	a3
	addi	a3, a3, 3
	wsr.epc1	a3
	jx	a4

start:
	movi	a2, 0
	wsr.intenable	a2
	wsr.exccause	a2
	wsr.excvaddr	a2
	wsr.windowbase	a2
	rsync
	movi	a2, 1
	wsr.windowstart	a2
	movi	a2, -1
	wsr.intclear	a2
	movi	a2, results
	wsr.misc0	a2
	movi	a1, stack_end - 64
	movi	a2, 0x20		/* user mode, all interrupts */
	wsr.ps	a2
	rsync

#ifdef DIFFERENCES
#include "differences.S"
	j	.Lfill
#endif

/* Exceptions */
	case	1
	movi	a2, 100
	movi	a3, 0
	quou	a2, a2, a3
	case	2
	quos	a2, a2, a3
	case	3
	remu	a2, a2, a3
	case	4
	rems	a2, a2, a3
	case	5
	ill
	case	6
	ill.n
	case	7
	syscall
	case	8
	movi	a3, memory + 2
	l32ai	a2, a3, 0
	case	9
	s32ri	a2, a3, 0
	case	10
	s32c1i	a2, a3, 0
	case	11
	addi	a3, a3, 1
	l32i	a2, a3, 0
	call0	note
	case	12
	l16ui	a2, a3, 0
	call0	note
	case	17
	retw
	case	18
	retw.n
	case	19			/* movsp while the caller is on the stack */
	set_ps	0x40020
	movsp	a2, a1
	set_ps	0x20

	case	20			/* in kernel mode, without PS.UM */
	set_ps	0
	movi	a3, 0
	quou	a2, a2, a3
	case	21			/* and with all interrupts off */
	set_ps	0xf
	quou	a2, a2, a3
	case	22			/* an exception in the handler of one */
	movi	a4, fault_action
	movi	a5, fault_twice
	s32i	a5, a4, 0
	set_ps	0x20
	movi	a3, 0
	quou	a2, a2, a3
	movi	a4, fault_action
	movi	a5, 0
	s32i	a5, a4, 0

/* Software interrupts: 7 has level 1, 29 level 3 */
	on_interrupt	clear_software
	movi	a2, (1 << 7) | (1 << 29)
	wsr.intenable	a2
	case	30
	movi	a2, 1 << 7
	wsr.intset	a2
	rsync
	nop
	nop
	case	31
	movi	a2, 1 << 29
	wsr.intset	a2
	rsync
	nop
	nop
	case	32			/* both: the higher level first */
	movi	a3, clear_level
	movi	a4, action
	s32i	a3, a4, 0
	rsil	a3, 15
	movi	a2, (1 << 7) | (1 << 29)
	wsr.intset	a2
	rsync
	rsr.interrupt	a2
	call0	note
	rsil	a3, 0
	rsync
	nop
	nop
	case	33			/* not enabled */
	movi	a2, 1 << 29
	wsr.intenable	a2
	movi	a2, 1 << 7
	wsr.intset	a2
	rsync
	nop
	rsr.interrupt	a2
	call0	note
	movi	a2, (1 << 7) | (1 << 29)
	wsr.intenable	a2
	rsync
	nop
	nop
	case	34			/* level 2 keeps level 1 away, not level 3 */
	rsil	a3, 2
	movi	a2, (1 << 7) | (1 << 29)
	wsr.intset	a2
	rsync
	nop
	nop
	movi	a2, 1 << 7
	wsr.intclear	a2
	rsync
	case	35			/* the exception mode keeps levels 1 to 3 away */
	set_ps	0x30
	movi	a2, (1 << 7) | (1 << 29)
	wsr.intset	a2
	rsync
	nop
	rsr.interrupt	a2
	set_ps	0x3f
	movi	a4, -1
	wsr.intclear	a4
	set_ps	0x2f
	call0	note
	set_ps	0x20
	case	36			/* a level 3 interrupt in the handler of level 1 */
	on_interrupt	nest
	movi	a2, 1 << 7
	wsr.intset	a2
	rsync
	nop
	nop
	on_interrupt	clear_software
	case	37			/* only software interrupts can be set and cleared */
	rsil	a3, 15
	movi	a2, (1 << 7) | (1 << 29) | 1
	wsr.intset	a2
	rsync
	rsr.interrupt	a2
	call0	note
	movi	a2, -1
	wsr.intclear	a2
	rsync
	rsr.interrupt	a2
	call0	note
	rsil	a3, 0

/* Timers: 0 is interrupt 6 (level 1), 1 is 15 (level 3), 2 is 16 (level 5) */
	on_interrupt	stop_timers
	.irp	timer, 0, 1, 2
	case	40 + \timer
	movi	a3, 1000
	rsr.ccount	a2
	add	a3, a2, a3
	wsr.ccompare\timer	a3
	esync
	movi	a2, 0x18040
	wsr.intenable	a2
	movi	a3, 2000
1:	addi	a3, a3, -1
	bnez	a3, 1b
	rsil	a3, 15
	rsr.interrupt	a2
	call0	note
	movi	a3, 0
	wsr.ccompare\timer	a3	/* takes the interrupt away */
	esync
	rsr.interrupt	a2
	call0	note
	rsil	a3, 0
	.endr

	case	44			/* a timer that was started late is not missed after a wrap */
	rsil	a3, 15
	movi	a3, 100
	wsr.ccount	a3
	esync
	movi	a3, 50
	wsr.ccompare0	a3
	esync
	movi	a3, 100
1:	addi	a3, a3, -1
	bnez	a3, 1b
	rsr.interrupt	a2
	call0	note
	movi	a3, -20
	wsr.ccount	a3
	movi	a3, 100
1:	addi	a3, a3, -1
	bnez	a3, 1b
	rsr.interrupt	a2
	call0	note
	stop_all_timers
	rsil	a3, 0

/* waiti: until an interrupt above its level, and then behind it */
	.irp	timer, 0, 1, 2
	case	50 + \timer
	rsil	a3, 15
	rsr.ccount	a2
	movi	a3, 3000
	add	a3, a2, a3
	wsr.ccompare\timer	a3
	esync
	movi	a2, 0x18040
	wsr.intenable	a2
	movi	a2, 0
	movi	a3, 0
	waiti	0
	nop
	rsil	a3, 0
	.endr
/* The clock: what CCOUNT has behind a write, an exception and a window handler */
	case	54
	movi	a3, 1000
	wsr.ccount	a3
	rsr.ccount	a2
	movi	a3, 0
	quou	a3, a3, a3
	rsr.ccount	a3
	call0	note

/* The end of a loop body: an exception there, and an interrupt */
	case	60
	movi	a2, 0
	movi	a3, 0
	movi	a4, 3
	loop	a4, 1f
	addi	a2, a2, 1
	quou	a3, a3, a3
1:	call0	note
	case	61
	on_interrupt	clear_software
	movi	a5, (1 << 7) | (1 << 29)
	wsr.intenable	a5
	movi	a2, 0
	movi	a5, 1 << 7
	movi	a4, 3
	loop	a4, 1f
	addi	a2, a2, 1
	wsr.intset	a5
1:	nop
	call0	note
	case	62
	movi	a2, 0
	movi	a5, 1 << 29
	movi	a4, 3
	loop	a4, 1f
	addi	a2, a2, 1
	wsr.intset	a5
1:	nop
	call0	note

/* The FPU is off, then on */
	movi	a2, 0
	wsr.intenable	a2
	wsr.cpenable	a2
	rsync
	case	80
	add.s	f0, f1, f2
	case	81
	movi	a3, memory
	lsip	f0, a3, 4
	case	84
	olt.s	b0, f1, f2
	case	85
	movi	a4, 1
	wsr.cpenable	a4
	rsync
	movi	a4, 2
	wur.fcr	a4
	movi	a2, 0
	rur.fcr	a2
	call0	note
	movi	a4, 0
	wur.fcr	a4
	movi	a3, memory
	movi	a4, 0x3fc00000
	s32i	a4, a3, 0
	addi	a4, a4, 1
	s32i	a4, a3, 4
	addi	a4, a4, 1
	s32i	a4, a3, 8
	addi	a4, a4, 1
	s32i	a4, a3, 12
	case	86
	lsi	f1, a3, 4
	rfr	a2, f1
	call0	note
	case	87
	lsip	f2, a3, 8
	rfr	a2, f2
	call0	note
	case	88
	movi	a4, 4
	lsx	f3, a3, a4
	rfr	a2, f3
	call0	note
	case	89
	lsxp	f15, a3, a4
	rfr	a2, f15
	call0	note
	case	90
	ssi	f1, a3, 8
	l32i	a2, a3, 8
	call0	note
	case	91
	ssip	f2, a3, 4
	l32i	a2, a3, -4
	call0	note
	case	92
	movi	a4, 3			/* not aligned */
	ssx	f3, a3, a4
	l32i	a2, a3, 3
	call0	note
	case	93
	ssxp	f15, a3, a4
	l32i	a2, a3, -3
	call0	note
	lsxp	f0, a3, a4
	rfr	a2, f0
	call0	note

/* Fill the lines that are left */
.Lfill:
	rsr.misc0	a2
	movi	a3, results + 256 * LINES
	bgeu	a2, a3, .Lend
	case	99
	movi	a2, 0
	movi	a3, 0
	call0	note
	j	.Lfill
.Lend:
	movi	a2, finished
	jx	a2

/* Takes one interrupt away: that of the level */
	.align	4
clear_level:
	movi	a3, 1 << 7
	beqi	a5, 1, 1f
	movi	a3, 1 << 29
1:	wsr.intclear	a3
	ret

	.align	4
	.global	finished
finished:
	movi	a2, 0xf
	wsr.ps	a2
	rsync
	movi	a2, print
	jx	a2

	.section .rodata
	.align 4
	.global	words, blocks
words:	.word 16
blocks:	.word LINES

	.section .bss
	.align 16
frame:	.space 32 * 8
action:	.space 4
fault_action:	.space 4
memory:	.space 64
	.align 16
	.space 1024
stack_end:
	.align 16
	.global	results
results:	.space 256 * LINES
	.space	1024
