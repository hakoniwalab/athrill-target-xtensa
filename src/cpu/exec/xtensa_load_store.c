/*
 * Loads and stores of the address registers: at, as, offset. This processor
 * does them at any address, aligned or not.
 */
#include "xtensa_execute.h"

#define ADDRESS (AR(1) + UNSIGNED_VALUE(2))

static Std_ReturnType load(TargetCoreType *core, const XtensaInstruction *instruction, uint32 address, uint32 size)
{
	uint32 value;
	Std_ReturnType err = xtensa_load(core, address, size, &value);

	if (err == STD_E_OK) {
		AR(0) = value;
	}
	return err;
}

XTENSA_EXECUTE(L8UI)
{
	return load(core, instruction, ADDRESS, 1U);
}

XTENSA_EXECUTE(L16UI)
{
	return load(core, instruction, ADDRESS, 2U);
}

XTENSA_EXECUTE(L16SI)
{
	Std_ReturnType err = load(core, instruction, ADDRESS, 2U);

	if (err == STD_E_OK) {
		AR(0) = (uint32)(sint32)(sint16)AR(0);
	}
	return err;
}

XTENSA_EXECUTE(L32I)
{
	return load(core, instruction, ADDRESS, 4U);
}

/* l32r at, address */
XTENSA_EXECUTE(L32R)
{
	return load(core, instruction, UNSIGNED_VALUE(1), 4U);
}

XTENSA_EXECUTE(S8I)
{
	return xtensa_store(core, ADDRESS, 1U, AR(0) & 0xffU);
}

XTENSA_EXECUTE(S16I)
{
	return xtensa_store(core, ADDRESS, 2U, AR(0) & 0xffffU);
}

XTENSA_EXECUTE(S32I)
{
	return xtensa_store(core, ADDRESS, 4U, AR(0));
}

/* Store if memory still has the value of SCOMPARE1; the result is what it had. */
XTENSA_EXECUTE(S32C1I)
{
	uint32 address = ADDRESS;
	uint32 value;
	Std_ReturnType err = xtensa_load(core, address, 4U, &value);

	if ((err == STD_E_OK) && (value == core->reg.scompare1)) {
		err = xtensa_store(core, address, 4U, AR(0));
	}
	if (err == STD_E_OK) {
		AR(0) = value;
	}
	return err;
}
