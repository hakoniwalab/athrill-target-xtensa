/* Copyright 2026 Hakoniwa Laboratory
 * SPDX-License-Identifier: MIT
 *
 * The ROM jumps here with its stack and its register window handlers.
 */
	.section .text.entry, "ax"
	.global	_start
	.align	4
_start:
	entry	a1, 32
	call8	main
1:	waiti	15
	j	1b
