/*
 * See xtensa_state.h. The order of the values is the format: a change of it
 * needs a new version of the part (docs/state-versions.txt).
 */
#include "xtensa_state.h"
#include "xtensa_exec.h"
#include <string.h>

#define ALL_BITS 0xffffffffU
#define PS_BITS 0x0007ffffU
#define VECBASE_BITS 0xfffffc00U

static void window_and_loop(CpuRegisterType *reg, const AthrillStateIo *io)
{
	uint32 i;

	for (i = 0U; i < XTENSA_AR_NUM; i++) {
		ATHRILL_STATE_U32(io, reg, ar[i], ALL_BITS);
	}
	ATHRILL_STATE_U32(io, reg, pc, ALL_BITS);
	ATHRILL_STATE_U32(io, reg, window_base, XTENSA_WINDOW_STEPS - 1U);
	ATHRILL_STATE_U32(io, reg, window_start, 0xffffU);
	ATHRILL_STATE_U32(io, reg, sar, 0x3fU);
	ATHRILL_STATE_U32(io, reg, lbeg, ALL_BITS);
	ATHRILL_STATE_U32(io, reg, lend, ALL_BITS);
	ATHRILL_STATE_U32(io, reg, lcount, ALL_BITS);
	ATHRILL_STATE_U32(io, reg, ps, PS_BITS);
	ATHRILL_STATE_U32(io, reg, br, 0xffffU);
	ATHRILL_STATE_U32(io, reg, scompare1, ALL_BITS);
	ATHRILL_STATE_U32(io, reg, acc_low, ALL_BITS);
	ATHRILL_STATE_U32(io, reg, acc_high, 0xffU);
	for (i = 0U; i < 4U; i++) {
		ATHRILL_STATE_U32(io, reg, mr[i], ALL_BITS);
	}
}

static void exceptions(CpuRegisterType *reg, const AthrillStateIo *io)
{
	uint32 i;

	for (i = 1U; i < XTENSA_LEVEL_NUM; i++) {
		ATHRILL_STATE_U32(io, reg, epc[i], ALL_BITS);
		ATHRILL_STATE_U32(io, reg, eps[i], ALL_BITS);
		ATHRILL_STATE_U32(io, reg, excsave[i], ALL_BITS);
	}
	ATHRILL_STATE_U32(io, reg, depc, ALL_BITS);
	if ((ATHRILL_STATE_U32(io, reg, vecbase, ALL_BITS) & ~VECBASE_BITS) != 0U) {
		io->refuse(io->context, "misaligned vecbase");
	}
	ATHRILL_STATE_U32(io, reg, exccause, 0x3fU);
	ATHRILL_STATE_U32(io, reg, excvaddr, ALL_BITS);
	ATHRILL_STATE_U32(io, reg, interrupt, ALL_BITS);
	ATHRILL_STATE_U32(io, reg, intenable, ALL_BITS);
}

static void other_registers(CpuRegisterType *reg, const AthrillStateIo *io)
{
	uint32 i;

	ATHRILL_STATE_U32(io, reg, cpenable, 0xffU);
	ATHRILL_STATE_U32(io, reg, memctl, ALL_BITS);
	ATHRILL_STATE_U32(io, reg, atomctl, 0x3fU);
	ATHRILL_STATE_U32(io, reg, ddr, ALL_BITS);
	ATHRILL_STATE_U32(io, reg, icount, ALL_BITS);
	for (i = 0U; i < 2U; i++) {
		ATHRILL_STATE_U32(io, reg, ibreaka[i], ALL_BITS);
		ATHRILL_STATE_U32(io, reg, dbreaka[i], ALL_BITS);
	}
	for (i = 0U; i < XTENSA_REGION_NUM; i++) {
		ATHRILL_STATE_U32(io, reg, fetch_rights[i], 0xfU);
		ATHRILL_STATE_U32(io, reg, data_rights[i], 0xfU);
	}
	ATHRILL_STATE_U32(io, reg, debugcause, ALL_BITS);
	for (i = 0U; i < 4U; i++) {
		ATHRILL_STATE_U32(io, reg, misc[i], ALL_BITS);
	}
	ATHRILL_STATE_U32(io, reg, threadptr, ALL_BITS);
	for (i = 0U; i < XTENSA_FR_NUM; i++) {
		ATHRILL_STATE_U32(io, reg, fr[i], ALL_BITS);
	}
	ATHRILL_STATE_U32(io, reg, fcr, ALL_BITS);
	ATHRILL_STATE_U32(io, reg, fsr, ALL_BITS);
}

/* timer_clock can be one round of CCOUNT earlier or later than CCOMPARE alone says. */
static void timers(TargetCoreType *core, const AthrillStateIo *io)
{
	uint32 offset = ATHRILL_STATE_U32(io, &core->reg, ccount_offset, ALL_BITS);
	uint32 i;

	ATHRILL_STATE_U64(io, core, clock);
	for (i = 0U; i < XTENSA_TIMER_NUM; i++) {
		uint32 compare = ATHRILL_STATE_U32(io, &core->reg, ccompare[i], ALL_BITS);
		uint32 count = (uint32)ATHRILL_STATE_U64(io, core, timer_clock[i]) + offset;

		if (count != compare) {
			io->refuse(io->context, "a timer that does not fit its CCOMPARE");
		}
	}
}

void xtensa_core_state(TargetCoreType *core, const AthrillStateIo *io)
{
	if ((io->mode == ATHRILL_STATE_ASK) && (core->fault != NULL)) {
		io->refuse(io->context, "the simulator has stopped a core");
	}
	window_and_loop(&core->reg, io);
	exceptions(&core->reg, io);
	other_registers(&core->reg, io);
	timers(core, io);
	ATHRILL_STATE_U64(io, core, instructions);
	ATHRILL_STATE_BOOL(io, core, is_halt);
	ATHRILL_STATE_BOOL(io, core, is_stopped);
	ATHRILL_STATE_BOOL(io, core, was_halt);
	ATHRILL_STATE_BOOL(io, core, stop_is_new);
}

void xtensa_core_loaded(TargetCoreType *core, uint32 lines)
{
	xtensa_forget_code(core);
	memset(&core->memory_window, 0, sizeof(core->memory_window));
	core->event_test = core->clock;
	core->lines = lines;
	xtensa_update_window(core);
	xtensa_update_interrupts(core);
}
