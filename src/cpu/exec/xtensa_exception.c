/*
 * Exceptions, interrupts with their levels, and the timers in the core.
 *
 * The interrupts, their levels and the vectors are facts of the ESP32-S3: the
 * table of CPU interrupts in its Technical Reference Manual, and ESP-IDF's
 * core-isa.h and corebits.h.
 */
#include "xtensa_execute.h"

/* From VECBASE */
#define VECTOR_LEVEL2 0x180U		/* that of level 3 is 0x40 behind it, and so on */
#define VECTOR_LEVEL_SIZE 0x040U
#define VECTOR_KERNEL 0x300U
#define VECTOR_USER 0x340U
#define VECTOR_DOUBLE 0x3c0U

#define EXCEPTION_MODE_LEVEL 3U		/* PS.EXCM keeps levels 1 to 3 away */
#define DEBUG_LEVEL 6U
#define DEBUGCAUSE_BREAK 0x08U
#define DEBUGCAUSE_BREAK_N 0x10U

#define TIMER_PERIOD 0x100000000ULL	/* CCOUNT starts again */

static const uint32 level_interrupts[XTENSA_LEVEL_NUM] = {
	[1] = 0x000637ffU,
	[2] = 0x00380000U,
	[3] = 0x28c08800U,
	[4] = 0x53000000U,
	[5] = 0x84010000U,
	[7] = 0x00004000U,
};

#define LEVEL_TRIGGERED 0x8fbe333fU	/* they are there as long as their line is high */
#define NMI (1U << 14)			/* follows its line too; INTENABLE does not keep it away */

static const uint32 timer_interrupts[XTENSA_TIMER_NUM] = { 1U << 6, 1U << 15, 1U << 16 };

static uint32 current_level(const TargetCoreType *core)
{
	uint32 level = core->reg.ps & XTENSA_PS_INTLEVEL;

	return (((core->reg.ps & XTENSA_PS_EXCM) != 0U) && (level < EXCEPTION_MODE_LEVEL)) ? EXCEPTION_MODE_LEVEL : level;
}

uint32 xtensa_interrupts(const TargetCoreType *core)
{
	return core->reg.interrupt | (core->lines & (LEVEL_TRIGGERED | NMI));
}

/* The highest level with an interrupt that may come now; 0: none */
static uint32 next_level(const TargetCoreType *core)
{
	uint32 active = xtensa_interrupts(core) & (core->reg.intenable | NMI);
	uint32 current = current_level(core);
	uint32 level;

	if (active == 0U) {
		return 0U;
	}
	for (level = XTENSA_LEVEL_NUM - 1U; level > current; level--) {
		if ((active & level_interrupts[level]) != 0U) {
			return level;
		}
	}
	return 0U;
}

void xtensa_update_interrupts(TargetCoreType *core)
{
	uint32 i;

	if (core->is_stopped) {
		core->event_clock = UINT64_MAX;
		return;
	}
	if (next_level(core) != 0U) {
		core->event_clock = 0U;
		return;
	}
	core->event_clock = core->timer_clock[0];
	for (i = 1U; i < XTENSA_TIMER_NUM; i++) {
		if (core->timer_clock[i] < core->event_clock) {
			core->event_clock = core->timer_clock[i];
		}
	}
}

void xtensa_stop(TargetCoreType *core, std_bool stop)
{
	if (stop == core->is_stopped) {
		return;
	}
	core->is_stopped = stop;
	if (stop) {
		core->was_halt = core->is_halt;
		core->is_halt = TRUE;
		core->stop_is_new = TRUE;
	}
	else {
		core->is_halt = core->was_halt;
	}
	xtensa_update_interrupts(core);
}

void xtensa_set_lines(TargetCoreType *core, uint32 lines)
{
	uint32 rising = lines & ~core->lines;

	if (lines == core->lines) {
		return;
	}
	core->lines = lines;
	core->reg.interrupt |= rising & XTENSA_EDGE_INTERRUPTS;
	xtensa_update_interrupts(core);
}

void xtensa_update_timers(TargetCoreType *core)
{
	uint64 next = core->clock + 1U;
	uint32 i;

	for (i = 0U; i < XTENSA_TIMER_NUM; i++) {
		core->timer_clock[i] = next + (uint32)(core->reg.ccompare[i] - ((uint32)next + core->reg.ccount_offset));
	}
	xtensa_update_interrupts(core);
}

void xtensa_write_ccompare(TargetCoreType *core, uint32 timer, uint32 value)
{
	core->reg.ccompare[timer] = value;
	core->reg.interrupt &= ~timer_interrupts[timer];
	xtensa_update_timers(core);
}

static void enter(TargetCoreType *core, uint32 vector)
{
	core->reg.ps |= XTENSA_PS_EXCM;
	core->next_pc = core->reg.vecbase + vector;
	xtensa_update_window(core);
	xtensa_update_interrupts(core);
}

static void enter_level(TargetCoreType *core, uint32 level)
{
	core->reg.epc[level] = core->reg.pc;
	core->reg.eps[level] = core->reg.ps;
	core->reg.ps = (core->reg.ps & ~XTENSA_PS_INTLEVEL) | level;
	enter(core, VECTOR_LEVEL2 + ((level - 2U) * VECTOR_LEVEL_SIZE));
}

Std_ReturnType xtensa_exception(TargetCoreType *core, uint32 cause)
{
	core->reg.exccause = cause;
	if ((core->reg.ps & XTENSA_PS_EXCM) != 0U) {
		core->reg.depc = core->reg.pc;
		enter(core, VECTOR_DOUBLE);
	}
	else {
		core->reg.epc[1] = core->reg.pc;
		enter(core, ((core->reg.ps & XTENSA_PS_UM) != 0U) ? VECTOR_USER : VECTOR_KERNEL);
	}
	return XTENSA_E_EXCEPTION;
}

Std_ReturnType xtensa_address_exception(TargetCoreType *core, uint32 cause, uint32 address)
{
	core->reg.excvaddr = address;
	return xtensa_exception(core, cause);
}

void xtensa_run_event(TargetCoreType *core)
{
	uint32 level;
	uint32 i;

	for (i = 0U; i < XTENSA_TIMER_NUM; i++) {
		if (core->clock >= core->timer_clock[i]) {
			core->reg.interrupt |= timer_interrupts[i];
			core->timer_clock[i] += TIMER_PERIOD;
		}
	}
	level = next_level(core);
	if (level == 0U) {
		xtensa_update_interrupts(core);
		return;
	}
	core->is_halt = FALSE;
	if (level == 1U) {
		(void)xtensa_exception(core, XTENSA_CAUSE_INTERRUPT);
	}
	else {
		enter_level(core, level);
	}
	core->reg.pc = core->next_pc;
}

static Std_ReturnType return_with(TargetCoreType *core, uint32 ps, uint32 address)
{
	core->reg.ps = ps;
	core->next_pc = address;
	xtensa_update_window(core);
	xtensa_update_interrupts(core);
	return STD_E_OK;
}

XTENSA_EXECUTE(ILL)
{
	(void)instruction;
	return xtensa_exception(core, XTENSA_CAUSE_ILLEGAL);
}

XTENSA_EXECUTE(SYSCALL)
{
	(void)instruction;
	return xtensa_exception(core, XTENSA_CAUSE_SYSCALL);
}

/* Without effect where the debug level is reached already */
static Std_ReturnType debug_exception(TargetCoreType *core, uint32 cause)
{
	if (current_level(core) >= DEBUG_LEVEL) {
		return STD_E_OK;
	}
	core->reg.debugcause = cause;
	enter_level(core, DEBUG_LEVEL);
	return XTENSA_E_EXCEPTION;
}

XTENSA_EXECUTE(BREAK)
{
	(void)instruction;
	return debug_exception(core, DEBUGCAUSE_BREAK);
}

XTENSA_EXECUTE(BREAK_N)
{
	(void)instruction;
	return debug_exception(core, DEBUGCAUSE_BREAK_N);
}

XTENSA_EXECUTE(RFE)
{
	(void)instruction;
	return return_with(core, core->reg.ps & ~XTENSA_PS_EXCM, core->reg.epc[1]);
}

XTENSA_EXECUTE(RFDE)
{
	(void)instruction;
	return return_with(core, core->reg.ps, core->reg.depc);
}

/* rfi level */
XTENSA_EXECUTE(RFI)
{
	uint32 level = UNSIGNED_VALUE(0);

	if ((level < 2U) || (level >= XTENSA_LEVEL_NUM)) {
		return xtensa_fault(core, "rfi with a level that has no EPS", level);
	}
	return return_with(core, core->reg.eps[level], core->reg.epc[level]);
}

/* rsil at, level */
XTENSA_EXECUTE(RSIL)
{
	AR(0) = core->reg.ps;
	core->reg.ps = (core->reg.ps & ~XTENSA_PS_INTLEVEL) | UNSIGNED_VALUE(1);
	xtensa_update_interrupts(core);
	return STD_E_OK;
}

/* waiti level: the interrupt that ends it returns behind it. One that is there already comes at once. */
XTENSA_EXECUTE(WAITI)
{
	core->reg.ps = (core->reg.ps & ~XTENSA_PS_INTLEVEL) | UNSIGNED_VALUE(0);
	core->is_halt = next_level(core) == 0U;
	xtensa_update_interrupts(core);
	return STD_E_OK;
}
