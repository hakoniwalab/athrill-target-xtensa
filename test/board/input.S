/* An interrupt of level 3 ends waiti. It is off until main wants the next one. */
	.section .vectors, "ax"
	.org 0x1c0
	wsr.excsave3	a0
	movi	a0, 0
	wsr.intenable	a0
	rsync
	rsr.excsave3	a0
	rfi	3

	.section .text
	.align	4
	.global	print
print:
	waiti	15
	j	print
