/*
 * The 16 booleans of BR: b0 is bit 0.
 */
#include "xtensa_execute.h"

#define BR(place) ((core->reg.br >> VALUE(place)) & 1U)

static void set_boolean(TargetCoreType *core, sint32 number, uint32 value)
{
	core->reg.br = (core->reg.br & ~(1U << number)) | (value << number);
}

#define BOOLEAN(id, value) \
XTENSA_EXECUTE(id) \
{ \
	set_boolean(core, VALUE(0), (value)); \
	return STD_E_OK; \
}

BOOLEAN(ANDB, BR(1) & BR(2))
BOOLEAN(ANDBC, BR(1) & (BR(2) ^ 1U))
BOOLEAN(ORB, BR(1) | BR(2))
BOOLEAN(ORBC, BR(1) | (BR(2) ^ 1U))
BOOLEAN(XORB, BR(1) ^ BR(2))

/* 4 or 8 neighbours, of which the operand names the first */
#define NEIGHBOURS(count) ((core->reg.br >> VALUE(1)) & ((1U << (count)) - 1U))

BOOLEAN(ANY4, (NEIGHBOURS(4U) != 0U) ? 1U : 0U)
BOOLEAN(ANY8, (NEIGHBOURS(8U) != 0U) ? 1U : 0U)
BOOLEAN(ALL4, (NEIGHBOURS(4U) == 0xfU) ? 1U : 0U)
BOOLEAN(ALL8, (NEIGHBOURS(8U) == 0xffU) ? 1U : 0U)

/* bt bs, address */
XTENSA_EXECUTE(BT)
{
	if (BR(0) != 0U) {
		core->next_pc = UNSIGNED_VALUE(1);
	}
	return STD_E_OK;
}

XTENSA_EXECUTE(BF)
{
	if (BR(0) == 0U) {
		core->next_pc = UNSIGNED_VALUE(1);
	}
	return STD_E_OK;
}

/* movt ar, as, bt */
XTENSA_EXECUTE(MOVT)
{
	if (BR(2) != 0U) {
		AR(0) = AR(1);
	}
	return STD_E_OK;
}

XTENSA_EXECUTE(MOVF)
{
	if (BR(2) == 0U) {
		AR(0) = AR(1);
	}
	return STD_E_OK;
}
