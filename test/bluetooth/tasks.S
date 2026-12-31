/*
 * Two contexts. Force the callers onto their own stacks with the window
 * handlers of window/start.S. Only the delay's window is left in registers.
 */
	.text
	.literal_position
	.align 4
	.global vTaskDelay
	.type vTaskDelay, @function
vTaskDelay:
	entry	a1, 48
	bnei	a2, 1, .
	call8	spill
	s32i	a0, a1, 0
	movi	a3, other
	l32i	a4, a3, 0
	s32i	a1, a3, 0
	beqz	a4, first
	mov	a1, a4
	l32i	a0, a1, 0
	retw

first:
	movi	a1, task_stack + 4096 - 64
	movi	a4, task_stack + 4096
	addi	a5, a1, -16
	s32i	a4, a5, 4
	movi	a4, task
	l32i	a4, a4, 0
	movi	a10, 0
	callx8	a4
	j	.
	.size vTaskDelay, . - vTaskDelay

	.align 4
spill:
	.rept 7
	entry	a1, 32
	call8	1f
	retw
1:
	.endr
	entry	a1, 32
	retw
