/*
 * Branches, jumps, the hardware loop, and calls that do not move the window.
 */
#include "xtensa_execute.h"

/* The last operand of a branch is its address. */
#define BRANCH(id, address_place, condition) \
XTENSA_EXECUTE(id) \
{ \
	if (condition) { \
		core->next_pc = UNSIGNED_VALUE(address_place); \
	} \
	return STD_E_OK; \
}

BRANCH(BEQZ, 1, AR(0) == 0U)
BRANCH(BNEZ, 1, AR(0) != 0U)
BRANCH(BLTZ, 1, SIGNED_AR(0) < 0)
BRANCH(BGEZ, 1, SIGNED_AR(0) >= 0)
BRANCH(BEQ, 2, AR(0) == AR(1))
BRANCH(BNE, 2, AR(0) != AR(1))
BRANCH(BLT, 2, SIGNED_AR(0) < SIGNED_AR(1))
BRANCH(BGE, 2, SIGNED_AR(0) >= SIGNED_AR(1))
BRANCH(BLTU, 2, AR(0) < AR(1))
BRANCH(BGEU, 2, AR(0) >= AR(1))
BRANCH(BEQI, 2, SIGNED_AR(0) == VALUE(1))
BRANCH(BNEI, 2, SIGNED_AR(0) != VALUE(1))
BRANCH(BLTI, 2, SIGNED_AR(0) < VALUE(1))
BRANCH(BGEI, 2, SIGNED_AR(0) >= VALUE(1))
BRANCH(BLTUI, 2, AR(0) < UNSIGNED_VALUE(1))
BRANCH(BGEUI, 2, AR(0) >= UNSIGNED_VALUE(1))

/* Bits of the first register, chosen by the second */
BRANCH(BANY, 2, (AR(0) & AR(1)) != 0U)
BRANCH(BNONE, 2, (AR(0) & AR(1)) == 0U)
BRANCH(BALL, 2, (~AR(0) & AR(1)) == 0U)
BRANCH(BNALL, 2, (~AR(0) & AR(1)) != 0U)
BRANCH(BBC, 2, ((AR(0) >> (AR(1) & 31U)) & 1U) == 0U)
BRANCH(BBS, 2, ((AR(0) >> (AR(1) & 31U)) & 1U) != 0U)
BRANCH(BBCI, 2, ((AR(0) >> VALUE(1)) & 1U) == 0U)
BRANCH(BBSI, 2, ((AR(0) >> VALUE(1)) & 1U) != 0U)

XTENSA_EXECUTE(J)
{
	core->next_pc = UNSIGNED_VALUE(0);
	return STD_E_OK;
}

XTENSA_EXECUTE(JX)
{
	core->next_pc = AR(0);
	return STD_E_OK;
}

/* A return address follows from the pc: next_pc may be the start of a loop. */
#define CALL_LENGTH 3U

XTENSA_EXECUTE(CALL0)
{
	*xtensa_ar(core, 0) = core->reg.pc + CALL_LENGTH;
	core->next_pc = UNSIGNED_VALUE(0);
	return STD_E_OK;
}

XTENSA_EXECUTE(CALLX0)
{
	core->next_pc = AR(0);
	*xtensa_ar(core, 0) = core->reg.pc + CALL_LENGTH;
	return STD_E_OK;
}

XTENSA_EXECUTE(RET)
{
	(void)instruction;
	core->next_pc = *xtensa_ar(core, 0);
	return STD_E_OK;
}

/*
 * loop as, end. The end of the body is watched where instructions are
 * executed. LCOUNT is how often the body is repeated after its first time; a
 * loop that is skipped leaves it alone (docs/undecided.md).
 */
static Std_ReturnType start_loop(TargetCoreType *core, const XtensaInstruction *instruction, std_bool enter)
{
	core->reg.lbeg = core->reg.pc + instruction->length;
	core->reg.lend = UNSIGNED_VALUE(1);
	if (enter) {
		core->reg.lcount = AR(0) - 1U;
	}
	else {
		core->next_pc = core->reg.lend;
	}
	return STD_E_OK;
}

XTENSA_EXECUTE(LOOP)
{
	return start_loop(core, instruction, TRUE);
}

XTENSA_EXECUTE(LOOPNEZ)
{
	return start_loop(core, instruction, AR(0) != 0U);
}

XTENSA_EXECUTE(LOOPGTZ)
{
	return start_loop(core, instruction, SIGNED_AR(0) > 0);
}
