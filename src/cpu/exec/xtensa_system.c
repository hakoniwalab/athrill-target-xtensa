/*
 * Special registers and user registers.
 */
#include "xtensa_execute.h"
#include <stddef.h>

typedef enum {
	SR_LBEG = 0, SR_LEND = 1, SR_LCOUNT = 2, SR_SAR = 3, SR_BR = 4, SR_SCOMPARE1 = 12,
	SR_ACCLO = 16, SR_ACCHI = 17, SR_M0 = 32,
	SR_WINDOWBASE = 72, SR_WINDOWSTART = 73,
	SR_IBREAKENABLE = 96, SR_MEMCTL = 97, SR_ATOMCTL = 99, SR_DDR = 104, SR_IBREAKA0 = 128, SR_DBREAKA0 = 144,
	SR_DBREAKC0 = 160, SR_CONFIGID0 = 176, SR_CONFIGID1 = 208,
	SR_EPC1 = 177, SR_DEPC = 192, SR_EPS2 = 194, SR_EXCSAVE1 = 209, SR_CPENABLE = 224,
	SR_INTERRUPT = 226, SR_INTCLEAR = 227, SR_INTENABLE = 228,
	SR_PS = 230, SR_VECBASE = 231, SR_EXCCAUSE = 232, SR_DEBUGCAUSE = 233, SR_CCOUNT = 234, SR_PRID = 235,
	SR_ICOUNT = 236, SR_ICOUNTLEVEL = 237, SR_EXCVADDR = 238, SR_CCOMPARE0 = 240, SR_MISC0 = 244
} SpecialRegister;

#define UR_THREADPTR 231
#define UR_FCR 232
#define UR_FSR 233

#define SOFTWARE_INTERRUPTS 0x20000080U	/* a program sets and clears them */
#define CONFIGID0 0xc2f0fffeU		/* of the ESP32-S3: core-isa.h of ESP-IDF */
#define CONFIGID1 0x23090f1fU

#define FIELD(member, bits) { (uint16)offsetof(CpuRegisterType, member), (bits) }

/* Where a register is, and the bits it has; bits 0: special_register_function() has it, or nothing */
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
	[SR_MEMCTL] = FIELD(memctl, 0xffffffffU),
	[SR_ATOMCTL] = FIELD(atomctl, 0x3fU),
	[SR_DDR] = FIELD(ddr, 0xffffffffU),
	[SR_IBREAKA0] = FIELD(ibreaka[0], 0xffffffffU),
	[SR_IBREAKA0 + 1] = FIELD(ibreaka[1], 0xffffffffU),
	[SR_DBREAKA0] = FIELD(dbreaka[0], 0xffffffffU),
	[SR_DBREAKA0 + 1] = FIELD(dbreaka[1], 0xffffffffU),
	[SR_ICOUNT] = FIELD(icount, 0xffffffffU),
	[SR_INTENABLE] = FIELD(intenable, 0xffffffffU),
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

static uint32 *special_register(TargetCoreType *core, uint32 number)
{
	return (uint32 *)(void *)((uint8 *)&core->reg + special_registers[number].offset);
}

static Std_ReturnType no_special_register(TargetCoreType *core, uint32 number)
{
	return xtensa_fault(core, "this simulator does not have the special register", number);
}

/* Registers that are more than a place for a value */
static Std_ReturnType read_function(TargetCoreType *core, uint32 number, uint32 *value)
{
	switch (number) {
	case SR_INTERRUPT:
		*value = xtensa_interrupts(core);
		return STD_E_OK;
	case SR_CCOUNT:
		*value = (uint32)core->clock + core->reg.ccount_offset;
		return STD_E_OK;
	case SR_CCOMPARE0:
	case SR_CCOMPARE0 + 1:
	case SR_CCOMPARE0 + 2:
		*value = core->reg.ccompare[number - SR_CCOMPARE0];
		return STD_E_OK;
	case SR_DEBUGCAUSE:
		*value = core->reg.debugcause;
		return STD_E_OK;
	case SR_PRID:
		*value = (core->core_id == 0U) ? 0xcdcdU : 0xababU;
		return STD_E_OK;
	case SR_CONFIGID0:
		*value = CONFIGID0;
		return STD_E_OK;
	case SR_CONFIGID1:
		*value = CONFIGID1;
		return STD_E_OK;
	case SR_IBREAKENABLE:
	case SR_DBREAKC0:
	case SR_DBREAKC0 + 1:
	case SR_ICOUNTLEVEL:
		*value = 0U;
		return STD_E_OK;
	default:
		return no_special_register(core, number);
	}
}

static Std_ReturnType write_function(TargetCoreType *core, uint32 number, uint32 value)
{
	switch (number) {
	case SR_INTERRUPT:
		core->reg.interrupt |= value & SOFTWARE_INTERRUPTS;
		xtensa_update_interrupts(core);
		return STD_E_OK;
	case SR_INTCLEAR:
		core->reg.interrupt &= ~(value & (SOFTWARE_INTERRUPTS | XTENSA_EDGE_INTERRUPTS));
		xtensa_update_interrupts(core);
		return STD_E_OK;
	case SR_CCOUNT:
		core->reg.ccount_offset = value - (uint32)core->clock;
		xtensa_update_timers(core);
		return STD_E_OK;
	case SR_CCOMPARE0:
	case SR_CCOMPARE0 + 1:
	case SR_CCOMPARE0 + 2:
		xtensa_write_ccompare(core, number - SR_CCOMPARE0, value);
		return STD_E_OK;
	case SR_IBREAKENABLE:
	case SR_DBREAKC0:
	case SR_DBREAKC0 + 1:
	case SR_ICOUNTLEVEL:
		if (value == 0U) {
			return STD_E_OK;
		}
		return xtensa_fault(core, "this simulator does not have the breakpoints of the processor", value);
	default:
		return no_special_register(core, number);
	}
}

/* ACCHI has 8 bits, and is read with their sign. */
static Std_ReturnType read_special_register(TargetCoreType *core, uint32 number, uint32 *value)
{
	if (special_registers[number].bits == 0U) {
		return read_function(core, number, value);
	}
	*value = *special_register(core, number);
	if (number == SR_ACCHI) {
		*value = (uint32)(sint32)(sint8)*value;
	}
	return STD_E_OK;
}

static Std_ReturnType write_special_register(TargetCoreType *core, uint32 number, uint32 value)
{
	if (special_registers[number].bits == 0U) {
		return write_function(core, number, value);
	}
	*special_register(core, number) = value & special_registers[number].bits;
	switch (number) {
	case SR_PS:
		xtensa_update_window(core);
		xtensa_update_interrupts(core);
		break;
	case SR_WINDOWBASE:
	case SR_WINDOWSTART:
		xtensa_update_window(core);
		break;
	case SR_INTENABLE:
		xtensa_update_interrupts(core);
		break;
	default:
		break;
	}
	return STD_E_OK;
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
	uint32 value;
	Std_ReturnType err = read_special_register(core, UNSIGNED_VALUE(1), &value);

	if (err == STD_E_OK) {
		AR(0) = value;
	}
	return err;
}

XTENSA_EXECUTE(WSR)
{
	return write_special_register(core, UNSIGNED_VALUE(1), AR(0));
}

/* The register of the old window has the old value, also when WINDOWBASE changes. */
XTENSA_EXECUTE(XSR)
{
	uint32 value = AR(0);
	uint32 old;
	Std_ReturnType err = read_special_register(core, UNSIGNED_VALUE(1), &old);

	if (err == STD_E_OK) {
		AR(0) = old;
		err = write_special_register(core, UNSIGNED_VALUE(1), value);
	}
	return err;
}

/* The user register: err becomes an exception, or a stop when the simulator does not have it. */
static uint32 *user_register(TargetCoreType *core, const XtensaInstruction *instruction, Std_ReturnType *err)
{
	uint32 *place = NULL;

	switch (VALUE(1)) {
	case UR_THREADPTR:
		return &core->reg.threadptr;
	case UR_FCR:
		place = &core->reg.fcr;
		break;
	case UR_FSR:
		place = &core->reg.fsr;
		break;
	default:
		*err = xtensa_fault(core, "this simulator does not have the user register yet", UNSIGNED_VALUE(1));
		return NULL;
	}
	if ((core->reg.cpenable & XTENSA_CPENABLE_FPU) == 0U) {
		*err = xtensa_exception(core, XTENSA_CAUSE_COPROCESSOR0);
		return NULL;
	}
	return place;
}

/* rur at, number */
XTENSA_EXECUTE(RUR)
{
	Std_ReturnType err = STD_E_OK;
	const uint32 *place = user_register(core, instruction, &err);

	if (place != NULL) {
		AR(0) = *place;
	}
	return err;
}

XTENSA_EXECUTE(WUR)
{
	Std_ReturnType err = STD_E_OK;
	uint32 *place = user_register(core, instruction, &err);

	if (place != NULL) {
		*place = AR(0);
	}
	return err;
}

/*
 * The access rights of the regions. What each value allows is not checked:
 * docs/undecided.md. The instructions name a region by an address in it.
 */
static uint32 read_rights(const uint32 *rights, uint32 address)
{
	uint32 region = address >> XTENSA_REGION_SHIFT;

	return (region << XTENSA_REGION_SHIFT) | rights[region];
}

/* ritlb1 at, as */
XTENSA_EXECUTE(RITLB1)
{
	AR(0) = read_rights(core->reg.fetch_rights, AR(1));
	return STD_E_OK;
}

XTENSA_EXECUTE(RDTLB1)
{
	AR(0) = read_rights(core->reg.data_rights, AR(1));
	return STD_E_OK;
}

/* witlb at, as: the rights are in at */
XTENSA_EXECUTE(WITLB)
{
	core->reg.fetch_rights[AR(1) >> XTENSA_REGION_SHIFT] = AR(0) & 0xfU;
	return STD_E_OK;
}

XTENSA_EXECUTE(WDTLB)
{
	core->reg.data_rights[AR(1) >> XTENSA_REGION_SHIFT] = AR(0) & 0xfU;
	return STD_E_OK;
}

/*
 * rer at, as: the debug units of the core. They are not there: no debugger is
 * connected, nothing is traced or counted.
 */
XTENSA_EXECUTE(RER)
{
	AR(0) = 0U;
	return STD_E_OK;
}
