/*
 * Special registers and user registers. Those of exceptions, interrupts and
 * timers only keep what is written so far, or are not there yet.
 */
#include "xtensa_execute.h"
#include <stddef.h>

typedef enum {
	SR_LBEG = 0, SR_LEND = 1, SR_LCOUNT = 2, SR_SAR = 3, SR_BR = 4, SR_SCOMPARE1 = 12,
	SR_ACCLO = 16, SR_ACCHI = 17, SR_M0 = 32,
	SR_WINDOWBASE = 72, SR_WINDOWSTART = 73,
	SR_EPC1 = 177, SR_DEPC = 192, SR_EPS2 = 194, SR_EXCSAVE1 = 209, SR_CPENABLE = 224,
	SR_PS = 230, SR_VECBASE = 231, SR_EXCCAUSE = 232, SR_EXCVADDR = 238, SR_MISC0 = 244
} SpecialRegister;

#define UR_THREADPTR 231

#define FIELD(member, bits) { (uint16)offsetof(CpuRegisterType, member), (bits) }

/* Where a register is, and the bits it has; bits 0: not here yet */
typedef struct {
	uint16 offset;
	uint32 bits;
} RegisterField;

static const RegisterField special_registers[256] = {
	[SR_LBEG] = FIELD(lbeg, 0xffffffffU),
	[SR_LEND] = FIELD(lend, 0xffffffffU),
	[SR_LCOUNT] = FIELD(lcount, 0xffffffffU),
	[SR_SAR] = FIELD(sar, 0x3fU),
	[SR_BR] = FIELD(br, 0xffffU),
	[SR_SCOMPARE1] = FIELD(scompare1, 0xffffffffU),
	[SR_ACCLO] = FIELD(acc_low, 0xffffffffU),
	[SR_ACCHI] = FIELD(acc_high, 0xffU),
	[SR_M0] = FIELD(mr[0], 0xffffffffU),
	[SR_M0 + 1] = FIELD(mr[1], 0xffffffffU),
	[SR_M0 + 2] = FIELD(mr[2], 0xffffffffU),
	[SR_M0 + 3] = FIELD(mr[3], 0xffffffffU),
	[SR_WINDOWBASE] = FIELD(window_base, XTENSA_WINDOW_STEPS - 1U),
	[SR_WINDOWSTART] = FIELD(window_start, 0xffffU),
	[SR_EPC1] = FIELD(epc[1], 0xffffffffU),
	[SR_EPC1 + 1] = FIELD(epc[2], 0xffffffffU),
	[SR_EPC1 + 2] = FIELD(epc[3], 0xffffffffU),
	[SR_EPC1 + 3] = FIELD(epc[4], 0xffffffffU),
	[SR_EPC1 + 4] = FIELD(epc[5], 0xffffffffU),
	[SR_EPC1 + 5] = FIELD(epc[6], 0xffffffffU),
	[SR_EPC1 + 6] = FIELD(epc[7], 0xffffffffU),
	[SR_DEPC] = FIELD(depc, 0xffffffffU),
	[SR_EPS2] = FIELD(eps[2], 0xffffffffU),
	[SR_EPS2 + 1] = FIELD(eps[3], 0xffffffffU),
	[SR_EPS2 + 2] = FIELD(eps[4], 0xffffffffU),
	[SR_EPS2 + 3] = FIELD(eps[5], 0xffffffffU),
	[SR_EPS2 + 4] = FIELD(eps[6], 0xffffffffU),
	[SR_EPS2 + 5] = FIELD(eps[7], 0xffffffffU),
	[SR_EXCSAVE1] = FIELD(excsave[1], 0xffffffffU),
	[SR_EXCSAVE1 + 1] = FIELD(excsave[2], 0xffffffffU),
	[SR_EXCSAVE1 + 2] = FIELD(excsave[3], 0xffffffffU),
	[SR_EXCSAVE1 + 3] = FIELD(excsave[4], 0xffffffffU),
	[SR_EXCSAVE1 + 4] = FIELD(excsave[5], 0xffffffffU),
	[SR_EXCSAVE1 + 5] = FIELD(excsave[6], 0xffffffffU),
	[SR_EXCSAVE1 + 6] = FIELD(excsave[7], 0xffffffffU),
	[SR_CPENABLE] = FIELD(cpenable, 0xffU),
	[SR_PS] = FIELD(ps, 0x0007ffffU),
	[SR_VECBASE] = FIELD(vecbase, 0xfffffc00U),
	[SR_EXCCAUSE] = FIELD(exccause, 0x3fU),
	[SR_EXCVADDR] = FIELD(excvaddr, 0xffffffffU),
	[SR_MISC0] = FIELD(misc[0], 0xffffffffU),
	[SR_MISC0 + 1] = FIELD(misc[1], 0xffffffffU),
	[SR_MISC0 + 2] = FIELD(misc[2], 0xffffffffU),
	[SR_MISC0 + 3] = FIELD(misc[3], 0xffffffffU),
};

/* NULL: the simulator stops, and says so. */
static uint32 *special_register(TargetCoreType *core, uint32 number)
{
	if (special_registers[number].bits == 0U) {
		(void)xtensa_fault(core, "this simulator does not have the special register yet", number);
		return NULL;
	}
	return (uint32 *)(void *)((uint8 *)&core->reg + special_registers[number].offset);
}

/* ACCHI has 8 bits, and is read with their sign. */
static uint32 register_value(uint32 number, uint32 value)
{
	return (number == SR_ACCHI) ? (uint32)(sint32)(sint8)value : value;
}

static void write_special_register(TargetCoreType *core, uint32 *place, uint32 number, uint32 value)
{
	*place = value & special_registers[number].bits;
	if ((number == SR_WINDOWBASE) || (number == SR_WINDOWSTART) || (number == SR_PS)) {
		xtensa_update_window(core);
	}
}

XTENSA_EXECUTE(NOP)
{
	(void)core;
	(void)instruction;
	return STD_E_OK;
}

/* rsr at, number */
XTENSA_EXECUTE(RSR)
{
	const uint32 *place = special_register(core, UNSIGNED_VALUE(1));

	if (place == NULL) {
		return STD_E_SEGV;
	}
	AR(0) = register_value(UNSIGNED_VALUE(1), *place);
	return STD_E_OK;
}

XTENSA_EXECUTE(WSR)
{
	uint32 *place = special_register(core, UNSIGNED_VALUE(1));

	if (place == NULL) {
		return STD_E_SEGV;
	}
	write_special_register(core, place, UNSIGNED_VALUE(1), AR(0));
	return STD_E_OK;
}

/* The register of the old window has the old value, also when WINDOWBASE changes. */
XTENSA_EXECUTE(XSR)
{
	uint32 *place = special_register(core, UNSIGNED_VALUE(1));
	uint32 value;

	if (place == NULL) {
		return STD_E_SEGV;
	}
	value = AR(0);
	AR(0) = register_value(UNSIGNED_VALUE(1), *place);
	write_special_register(core, place, UNSIGNED_VALUE(1), value);
	return STD_E_OK;
}

/* rsil at, level */
XTENSA_EXECUTE(RSIL)
{
	AR(0) = core->reg.ps;
	core->reg.ps = (core->reg.ps & ~XTENSA_PS_INTLEVEL) | UNSIGNED_VALUE(1);
	return STD_E_OK;
}

static Std_ReturnType no_user_register(TargetCoreType *core, const XtensaInstruction *instruction)
{
	return xtensa_fault(core, "this simulator does not have the user register yet", UNSIGNED_VALUE(1));
}

/* rur at, number */
XTENSA_EXECUTE(RUR)
{
	if (VALUE(1) != UR_THREADPTR) {
		return no_user_register(core, instruction);
	}
	AR(0) = core->reg.threadptr;
	return STD_E_OK;
}

XTENSA_EXECUTE(WUR)
{
	if (VALUE(1) != UR_THREADPTR) {
		return no_user_register(core, instruction);
	}
	core->reg.threadptr = AR(0);
	return STD_E_OK;
}
