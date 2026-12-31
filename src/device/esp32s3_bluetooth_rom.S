/*
 * ESP32-S3 companion ROM. The calls come here with PS.CALLINC set.
 * The only writable words of the controller are in its registers.
 */
	.set STATUS, 0
	.set TX, 4
	.set READY, 8
	.set LENGTH, 12
	.set RX, 16
	.set SENT, 20
	.set AVAILABLE, 24
	.set RECEIVE, 28
	.set HANDLE, 32

	.text
	.align 4
device:	.word	0x600f0000
name:	.asciz	"btAthrill"
	.align 4
task_name: .word name
task_entry: .word task
stack_size: .word 4096

	/* Addresses from the program's ELF, filled at startup. */
	.org 0x40
	.global create, delete, delay
create:	.word	0
delete:	.word	0
delay:	.word	0

	.macro function label, frame=32
	.align 4
	.global \label
\label:
	entry	a1, \frame
	.endm

	function init, 48
	l32r	a3, device
	l32i	a4, a3, STATUS
	bnez	a4, bad_state
	beqz	a2, bad_argument
	l32r	a10, task_entry
	l32r	a11, task_name
	l32r	a12, stack_size
	movi	a13, 0
	movi	a14, 23
	addi	a15, a3, HANDLE
	s32i	a13, a1, 0		/* core 0, seventh argument */
	l32r	a4, create
	callx8	a4
	beqz	a10, no_memory
	movi	a2, 1
	s32i	a2, a3, STATUS
	j	ok
no_memory:
	movi	a2, 0x101
	retw
bad_argument:
	movi	a2, 0x102
	retw
bad_state:
	movi	a2, 0x103
	retw

	function enable
	l32r	a3, device
	l32i	a4, a3, STATUS
	bnei	a4, 1, bad_state
	bnei	a2, 1, bad_argument
	movi	a4, 2
	s32i	a4, a3, STATUS
	j	ok

	function disable
	l32r	a3, device
	l32i	a4, a3, STATUS
	bnei	a4, 2, bad_state
	movi	a4, 1
	s32i	a4, a3, STATUS
	movi	a4, 0
	s32i	a4, a3, AVAILABLE
	s32i	a4, a3, RECEIVE
	j	ok

	function deinit
	l32r	a3, device
	l32i	a4, a3, STATUS
	bnei	a4, 1, bad_state
	l32i	a10, a3, HANDLE
	l32r	a4, delete
	callx8	a4
	movi	a4, 0
	s32i	a4, a3, HANDLE
	s32i	a4, a3, STATUS
	j	ok

	function get_status
	l32r	a3, device
	l32i	a2, a3, STATUS
	retw

	function check_send_available
	l32r	a3, device
	l32i	a2, a3, READY
	retw

	function send_packet
	l32r	a4, device
	l32i	a5, a4, STATUS
	bnei	a5, 2, done
	extui	a3, a3, 0, 16
	beqz	a3, done
send:
	l8ui	a5, a2, 0
	s32i	a5, a4, TX
	addi	a2, a2, 1
	addi	a3, a3, -1
	bnez	a3, send
done:
	retw

	function register_callback
	l32r	a3, device
	l32i	a4, a3, STATUS
	bnei	a4, 2, disabled
	l32i	a4, a2, 0
	l32i	a5, a2, 4
	s32i	a4, a3, AVAILABLE
	s32i	a5, a3, RECEIVE
	j	ok
disabled:
	movi	a2, -1
	retw

	function power
ok:
	movi	a2, 0
	retw

	/* At most 258 bytes of H4 event, or 32 of ACL data. Leave room
	 * above the packet for the window handlers and the next call. */
	function task, 304
	l32r	a3, device
again:
	l32i	a4, a3, SENT
	beqz	a4, next
	s32i	a4, a3, SENT
	l32i	a4, a3, AVAILABLE
	beqz	a4, next
	callx8	a4
next:
	l32i	a4, a3, LENGTH
	beqz	a4, sleep
	mov	a5, a1
	add	a6, a5, a4
read:
	l32i	a7, a3, RX
	s8i	a7, a5, 0
	addi	a5, a5, 1
	bne	a5, a6, read
	l32i	a5, a3, RECEIVE
	beqz	a5, next
	mov	a10, a1
	mov	a11, a4
	callx8	a5
	j	next
sleep:
	movi	a10, 1
	l32r	a4, delay
	callx8	a4
	j	again
