/*
 * What the instructions do. So far only those of test/hello: the frame that
 * the others go into.
 */
#include "xtensa_exec.h"

static Std_ReturnType execute_nothing(TargetCoreType *core, const XtensaInstruction *instruction)
{
	(void)core;
	(void)instruction;
	return STD_E_OK;
}

/* movi at, value */
static Std_ReturnType execute_movi(TargetCoreType *core, const XtensaInstruction *instruction)
{
	*xtensa_ar(core, instruction->operand[0]) = (uint32)instruction->operand[1];
	return STD_E_OK;
}

/* addi at, as, value */
static Std_ReturnType execute_addi(TargetCoreType *core, const XtensaInstruction *instruction)
{
	uint32 source = *xtensa_ar(core, instruction->operand[1]);

	*xtensa_ar(core, instruction->operand[0]) = source + (uint32)instruction->operand[2];
	return STD_E_OK;
}

/* l32r at, address */
static Std_ReturnType execute_l32r(TargetCoreType *core, const XtensaInstruction *instruction)
{
	uint32 value;
	Std_ReturnType err = xtensa_load(core, (uint32)instruction->operand[1], 4U, &value);

	if (err == STD_E_OK) {
		*xtensa_ar(core, instruction->operand[0]) = value;
	}
	return err;
}

/* l8ui at, as, offset */
static Std_ReturnType execute_l8ui(TargetCoreType *core, const XtensaInstruction *instruction)
{
	uint32 address = *xtensa_ar(core, instruction->operand[1]) + (uint32)instruction->operand[2];
	uint32 value;
	Std_ReturnType err = xtensa_load(core, address, 1U, &value);

	if (err == STD_E_OK) {
		*xtensa_ar(core, instruction->operand[0]) = value;
	}
	return err;
}

/* s8i at, as, offset */
static Std_ReturnType execute_s8i(TargetCoreType *core, const XtensaInstruction *instruction)
{
	uint32 address = *xtensa_ar(core, instruction->operand[1]) + (uint32)instruction->operand[2];

	return xtensa_store(core, address, 1U, *xtensa_ar(core, instruction->operand[0]) & 0xffU);
}

/* beqz as, address */
static Std_ReturnType execute_beqz(TargetCoreType *core, const XtensaInstruction *instruction)
{
	if (*xtensa_ar(core, instruction->operand[0]) == 0U) {
		core->next_pc = (uint32)instruction->operand[1];
	}
	return STD_E_OK;
}

/* j address */
static Std_ReturnType execute_j(TargetCoreType *core, const XtensaInstruction *instruction)
{
	core->next_pc = (uint32)instruction->operand[0];
	return STD_E_OK;
}

const XtensaExecutor xtensa_executors[XTENSA_INSTRUCTION_NUM] = {
	[XTENSA_NOP] = execute_nothing,
	[XTENSA_NOP_N] = execute_nothing,
	[XTENSA_MOVI] = execute_movi,
	[XTENSA_MOVI_N] = execute_movi,
	[XTENSA_ADDI] = execute_addi,
	[XTENSA_ADDI_N] = execute_addi,
	[XTENSA_L32R] = execute_l32r,
	[XTENSA_L8UI] = execute_l8ui,
	[XTENSA_S8I] = execute_s8i,
	[XTENSA_BEQZ] = execute_beqz,
	[XTENSA_BEQZ_N] = execute_beqz,
	[XTENSA_J] = execute_j,
};
