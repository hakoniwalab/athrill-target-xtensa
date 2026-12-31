#ifndef XTENSA_EXEC_H
#define XTENSA_EXEC_H

#include "target_cpu.h"

#define XTENSA_RESET_VECTOR 0x40000400U
#define XTENSA_RESET_VECBASE 0x40000000U

/*
 * What an instruction does, by its XtensaInstructionId. An executor finds the
 * operands in the order of the assembler, and core->next_pc behind the
 * instruction; a jump changes that. NULL: this simulator does not have the
 * instruction yet.
 */
extern const XtensaExecutor xtensa_executors[XTENSA_INSTRUCTION_NUM];

#ifdef ATHRILL_ENABLE_JIT
#define XTENSA_SR_SAR 3
#define XTENSA_SR_CCOUNT 234
void xtensa_report_stop(const TargetCoreType *core, const XtensaDecodedInstruction *entry);
#endif

/* EXCCAUSE */
#define XTENSA_CAUSE_ILLEGAL 0U
#define XTENSA_CAUSE_SYSCALL 1U
#define XTENSA_CAUSE_INTERRUPT 4U	/* of level 1 */
#define XTENSA_CAUSE_ALLOCA 5U		/* movsp */
#define XTENSA_CAUSE_DIVISION 6U
#define XTENSA_CAUSE_ALIGNMENT 9U
#define XTENSA_CAUSE_FETCH_PROHIBITED 20U
#define XTENSA_CAUSE_LOAD_PROHIBITED 28U
#define XTENSA_CAUSE_STORE_PROHIBITED 29U
#define XTENSA_CAUSE_COPROCESSOR0 32U	/* the FPU, while CPENABLE has it off */

/*
 * The instruction has no result, and the program goes on in the handler of the
 * exception. An executor returns the result of these: XTENSA_E_EXCEPTION.
 */
#define XTENSA_E_EXCEPTION 100
#define XTENSA_E_ORDER 101	/* nothing was done: the other core has to come first (xtensa_batch.c) */
Std_ReturnType xtensa_exception(TargetCoreType *core, uint32 cause);
Std_ReturnType xtensa_address_exception(TargetCoreType *core, uint32 cause, uint32 address);

/* core->clock has reached core->event_clock: timers, and an interrupt before the next instruction */
void xtensa_run_event(TargetCoreType *core);
#define XTENSA_EDGE_INTERRUPTS 0x50400400U	/* a rise of the line stays until INTCLEAR */

/* INTERRUPT as a program reads it */
uint32 xtensa_interrupts(const TargetCoreType *core);
/* The levels of the 32 interrupt lines. Those of interrupts that the core makes itself do nothing. */
void xtensa_set_lines(TargetCoreType *core, uint32 lines);
/* After a change of PS, INTERRUPT or INTENABLE */
void xtensa_update_interrupts(TargetCoreType *core);
/* After a change of CCOUNT or CCOMPARE */
void xtensa_update_timers(TargetCoreType *core);
void xtensa_write_ccompare(TargetCoreType *core, uint32 timer, uint32 value);

/* The simulator cannot go on; the reason is printed with the instruction. */
Std_ReturnType xtensa_fault(TargetCoreType *core, const char *reason, uint32 address);

/* After a change of WINDOWBASE, WINDOWSTART or PS */
void xtensa_update_window(TargetCoreType *core);
/* The instruction reaches registers that a caller still has. */
void xtensa_window_overflow(TargetCoreType *core);

/* Memory and devices; the address need not be aligned in memory. */
Std_ReturnType xtensa_load(TargetCoreType *core, uint32 address, uint32 size, uint32 *value);
Std_ReturnType xtensa_store(TargetCoreType *core, uint32 address, uint32 size, uint32 value);

/* Fetch and decode the instruction at the pc. single has room for one outside the decode cache. */
Std_ReturnType xtensa_fetch(TargetCoreType *core, XtensaDecodedInstruction *single,
	const XtensaDecodedInstruction **instruction);
void xtensa_forget_code(TargetCoreType *core);

/* The reset of one core at a clock of the machine */
void xtensa_reset(TargetCoreType *core, uint64 clock);
/* The core stands still, or goes on where it was. */
void xtensa_stop(TargetCoreType *core, std_bool stop);

/* The machine is gone. */
void xtensa_cpu_destroy(void);

#endif
