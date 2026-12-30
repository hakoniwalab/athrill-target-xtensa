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

/* The machine is gone. */
void xtensa_cpu_destroy(void);

#endif
