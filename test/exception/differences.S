/*
 * Cases for exception.S where esp-emu does something else, or stops:
 * docs/undecided.md has the reasons for what this simulator does.
 */
	case	70			/* nothing is at the lowest addresses */
	movi	a3, 0
	l32i	a2, a3, 4
	case	71
	s32i	a2, a3, 4
	case	72
	movi	a4, fault_action
	movi	a5, return_to_program
	s32i	a5, a4, 0
	movi	a3, 0x20
	callx0	a3
	movi	a4, fault_action
	movi	a5, 0
	s32i	a5, a4, 0
	case	73			/* entry without the window */
	j	1f
	.align	4
1:	entry	a1, 32
	case	74			/* an interrupt from outside cannot be made by a program */
	rsil	a3, 15
	movi	a2, 1 | (1 << 6) | (1 << 7) | (1 << 10) | (1 << 14) | (1 << 29)
	wsr.intset	a2
	rsync
	rsr.interrupt	a2
	call0	note
	movi	a2, -1
	wsr.intclear	a2
	case	75			/* a program breaks into the level of the debugger */
	on_interrupt	behind_break
	set_ps	0x25
	break	1, 2
	break.n	3
	rsr.debugcause	a2
	set_ps	0x26			/* not from this level on */
	break	1, 2
	call0	note
	set_ps	0x20
	on_interrupt	stop_timers
	case	53			/* level 2 sleeps through timer 0 */
	rsil	a3, 15
	rsr.ccount	a2
	movi	a3, 500
	add	a3, a2, a3
	wsr.ccompare0	a3
	add	a3, a3, a3
	sub	a3, a3, a2
	movi	a4, 1500
	add	a3, a2, a4
	wsr.ccompare1	a3
	esync
	movi	a2, 0x18040
	wsr.intenable	a2
	movi	a2, 0
	movi	a3, 0
	waiti	2
	nop
	rsil	a3, 15
	stop_all_timers
	rsil	a3, 0

	j	1f

	.align	4
return_to_program:
	rsr.excsave1	a3		/* a0 of the program: behind its call */
	wsr.epc1	a3
	ret

	.align	4
behind_break:
	mov.n	a2, a0
	rsr.epc6	a3
	call0	length
	add	a3, a3, a4
	wsr.epc6	a3
	jx	a2
1:
	movi	a2, 0
	wsr.intenable	a2
	wsr.cpenable	a2
	rsync
	case	82			/* the registers of the FPU that is off */
	wur.fcr	a3
	case	83
	rur.fsr	a2
