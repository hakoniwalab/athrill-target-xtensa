/*
 * The register window: calls that move it, and the exceptions that spill the
 * registers of callers to the stack and bring them back.
 *
 * WINDOWSTART has a bit for each step of WINDOWBASE where the window of a
 * function begins. A function may use its registers up to the next such bit.
 */
#include "xtensa_execute.h"

/* From VECBASE */
#define VECTOR_OVERFLOW4 0x000U
#define VECTOR_UNDERFLOW4 0x040U
#define VECTOR_OVERFLOW8 0x080U
#define VECTOR_UNDERFLOW8 0x0c0U
#define VECTOR_OVERFLOW12 0x100U
#define VECTOR_UNDERFLOW12 0x140U

#define CALL_LENGTH 3U
#define SAME_GIGABYTE 0xc0000000U	/* a return address has the size of the call there */

static uint32 step(uint32 base, uint32 steps)
{
	return (base + steps) % XTENSA_WINDOW_STEPS;
}

/* Whether a window begins so many steps after the present one, or before it */
static std_bool starts_at(const TargetCoreType *core, uint32 steps)
{
	return ((core->reg.window_start >> step(core->reg.window_base, steps)) & 1U) != 0U;
}

static std_bool starts_before(const TargetCoreType *core, uint32 steps)
{
	return starts_at(core, XTENSA_WINDOW_STEPS - steps);
}

static std_bool exceptions_on(const TargetCoreType *core)
{
	return (core->reg.ps & (XTENSA_PS_WOE | XTENSA_PS_EXCM)) == XTENSA_PS_WOE;
}

void xtensa_update_window(TargetCoreType *core)
{
	core->window_free = 0U;
	while ((core->window_free < 3U) && (!exceptions_on(core) || !starts_at(core, core->window_free + 1U))) {
		core->window_free++;
	}
}

static void raise(TargetCoreType *core, uint32 old_base, uint32 vector)
{
	core->reg.epc[1] = core->reg.pc;
	core->reg.ps = (core->reg.ps & ~XTENSA_PS_OWB) | XTENSA_PS_EXCM | (old_base << XTENSA_PS_OWB_SHIFT);
	core->next_pc = core->reg.vecbase + vector;
	xtensa_update_window(core);
}

/* The handler sees the window that is in the way: its size says which handler. */
void xtensa_window_overflow(TargetCoreType *core)
{
	uint32 old_base = core->reg.window_base;
	uint32 vector = VECTOR_OVERFLOW12;

	core->reg.window_base = step(old_base, core->window_free + 1U);
	if (starts_at(core, 1U)) {
		vector = VECTOR_OVERFLOW4;
	}
	else if (starts_at(core, 2U)) {
		vector = VECTOR_OVERFLOW8;
	}
	raise(core, old_base, vector);
}

/* The size of the call goes into the top of the return address, and to ENTRY. */
static Std_ReturnType call(TargetCoreType *core, uint32 steps, uint32 address)
{
	uint32 return_address = core->reg.pc + CALL_LENGTH;

	*xtensa_ar(core, (sint32)(steps * XTENSA_WINDOW_UNIT)) = (return_address & ~SAME_GIGABYTE) | (steps << 30);
	core->reg.ps = (core->reg.ps & ~XTENSA_PS_CALLINC) | (steps << XTENSA_PS_CALLINC_SHIFT);
	core->next_pc = address;
	return STD_E_OK;
}

XTENSA_EXECUTE(CALL4)
{
	return call(core, 1U, UNSIGNED_VALUE(0));
}

XTENSA_EXECUTE(CALL8)
{
	return call(core, 2U, UNSIGNED_VALUE(0));
}

XTENSA_EXECUTE(CALL12)
{
	return call(core, 3U, UNSIGNED_VALUE(0));
}

XTENSA_EXECUTE(CALLX4)
{
	return call(core, 1U, AR(0));
}

XTENSA_EXECUTE(CALLX8)
{
	return call(core, 2U, AR(0));
}

XTENSA_EXECUTE(CALLX12)
{
	return call(core, 3U, AR(0));
}

/* entry as, size of the stack frame */
XTENSA_EXECUTE(ENTRY)
{
	uint32 steps = (core->reg.ps & XTENSA_PS_CALLINC) >> XTENSA_PS_CALLINC_SHIFT;
	uint32 stack;

	if (!exceptions_on(core) || ((uint32)VALUE(0) >= XTENSA_WINDOW_UNIT)) {
		return xtensa_fault(core, "entry without the window, and there are no exceptions yet", core->reg.ps);
	}
	if (steps > core->window_free) {
		xtensa_window_overflow(core);
		return STD_E_OK;
	}
	stack = AR(0) - UNSIGNED_VALUE(1);
	core->reg.window_base = step(core->reg.window_base, steps);
	core->reg.window_start |= 1U << core->reg.window_base;
	AR(0) = stack;
	xtensa_update_window(core);
	return STD_E_OK;
}

/* The steps to the window of the caller; 0: it is not in the registers */
static uint32 caller_steps(const TargetCoreType *core)
{
	uint32 steps;

	for (steps = 1U; steps <= 3U; steps++) {
		if (starts_before(core, steps)) {
			return steps;
		}
	}
	return 0U;
}

XTENSA_EXECUTE(RETW)
{
	static const uint32 vectors[] = { 0U, VECTOR_UNDERFLOW4, VECTOR_UNDERFLOW8, VECTOR_UNDERFLOW12 };
	uint32 return_address = *xtensa_ar(core, 0);
	uint32 steps = return_address >> 30;
	uint32 found = caller_steps(core);
	uint32 old_base = core->reg.window_base;

	(void)instruction;
	if (!exceptions_on(core) || (steps == 0U) || ((found != 0U) && (found != steps))) {
		return xtensa_fault(core, "retw without a window to return to, and there are no exceptions yet", return_address);
	}
	core->reg.window_base = step(old_base, XTENSA_WINDOW_STEPS - steps);
	if (found == 0U) {
		raise(core, old_base, vectors[steps]);
		return STD_E_OK;
	}
	core->reg.window_start &= ~(1U << old_base);
	core->next_pc = (core->reg.pc & SAME_GIGABYTE) | (return_address & ~SAME_GIGABYTE);
	xtensa_update_window(core);
	return STD_E_OK;
}

/* The end of a handler: back to the instruction, which is executed again. */
static Std_ReturnType return_from_window(TargetCoreType *core, uint32 window_start)
{
	core->reg.window_start = window_start;
	core->reg.window_base = (core->reg.ps & XTENSA_PS_OWB) >> XTENSA_PS_OWB_SHIFT;
	core->reg.ps &= ~XTENSA_PS_EXCM;
	core->next_pc = core->reg.epc[1];
	xtensa_update_window(core);
	return STD_E_OK;
}

XTENSA_EXECUTE(RFWO)
{
	(void)instruction;
	return return_from_window(core, core->reg.window_start & ~(1U << core->reg.window_base));
}

XTENSA_EXECUTE(RFWU)
{
	(void)instruction;
	return return_from_window(core, core->reg.window_start | (1U << core->reg.window_base));
}

XTENSA_EXECUTE(ROTW)
{
	core->reg.window_base = step(core->reg.window_base, UNSIGNED_VALUE(0));
	xtensa_update_window(core);
	return STD_E_OK;
}

/* The stack pointer moves: the caller's registers must be here, not below the old one. */
XTENSA_EXECUTE(MOVSP)
{
	uint32 stack = AR(1);

	if (exceptions_on(core) && (caller_steps(core) == 0U)) {
		return xtensa_fault(core, "movsp with the caller on the stack, and there are no exceptions yet", stack);
	}
	AR(0) = stack;
	return STD_E_OK;
}
