/*
 * Many clocks of one core without a tick of the devices. With two cores,
 * Athrill's scheduler (src/main/athrill_core_scheduler.h) gives each one its
 * turns, up to the end of the same round.
 *
 * The result is that of one clock after the other: the devices have a tick
 * after each instruction that asks for one, the core looks for its timers and
 * interrupts before each instruction, and an access to a device happens in the
 * order of the clocks. Only what one core writes to memory may come to the
 * other one late, by a round at most.
 */
#include "cpu.h"
#include "cpuemu_ops.h"
#include "std_cpu_ops.h"
#include "xtensa_exec.h"
#ifdef ATHRILL_ENABLE_JIT
#include "xtensa_jit.h"
#endif
#ifdef ATHRILL_ENABLE_POLL_FAST_FORWARD
#include "poll_fast_forward.h"
#endif

/* On to the clock of the core's next cycle, not before next. After a change of the rate a core that was ahead waits. */
static void begin_cycle(const TargetCoreType *core, XtensaCpuClock *time, uint64 next)
{
	if (next > time->clock) {
		(void)xtensa_cpu_clock_advance(time, next);
	}
	while (!xtensa_cpu_clock_begins(time) || (time->cycles < core->clock)) {
		(void)xtensa_cpu_clock_advance(time, time->clock + 1U);
	}
}

/* A halted core sleeps until its next timer. FALSE: nothing of its own wakes it up to the last clock. */
static std_bool sleep_until_event(const TargetCoreType *core, XtensaCpuClock *time, uint64 last)
{
	uint64 clocks;

	if (core->event_clock <= time->cycles) {
		return TRUE;
	}
	if (core->event_clock == UINT64_MAX) {
		return FALSE;
	}
	clocks = core->event_clock - time->cycles;
	if (time->period != 0U) {
		clocks = xtensa_cpu_clock_until(time, clocks);
	}
	if (clocks > (last - time->clock)) {
		return FALSE;
	}
	(void)xtensa_cpu_clock_advance(time, time->clock + clocks);
	return TRUE;
}

static Std_ReturnType run(CpuType *cpu, CoreIdType id, uint64 max_clocks, uint64 *clock, CpuBatchEndType *end)
{
	TargetCoreType *core = &cpu->cores[id].core;
	XtensaDeviceState *device = &cpu->target_state.device;
	XtensaCpuClock time = device->cpu_clock;
	const uint64 last = *clock + max_clocks;
	Std_ReturnType err;

	*end = CpuBatchEnd_CLOCKS;
#ifdef ATHRILL_ENABLE_POLL_FAST_FORWARD
	device->poll_stop = FALSE;
#endif
	while (*clock != last) {
		begin_cycle(core, &time, *clock + 1U);
		if (core->is_halt && !sleep_until_event(core, &time, last)) {
			return STD_E_OK;	/* at the clock of the instruction that halted it */
		}
		if (time.clock > last) {
			*clock = last;
			return STD_E_OK;
		}
		*clock = time.clock;
		core->clock = time.cycles;
		core->event_test = time.cycles;
#ifdef ATHRILL_ENABLE_JIT
		uint64 done = 0U;

		err = STD_E_OK;
		if (device->jit != NULL && !core->is_halt && core->clock < core->event_clock
			&& core->reg.pc != cpu->halt.idle_pc) {
			err = xtensa_jit_run(cpu, id, &time, last, clock, &done);
		}
		if (done == 0U && err == STD_E_OK) {
			err = cpu_supply_clock_for(cpu, id);
		}
#else
		err = cpu_supply_clock_for(cpu, id);
#endif
#ifdef ATHRILL_ENABLE_POLL_FAST_FORWARD
		if (device->poll_stop && !device->tick_now && err == STD_E_OK) {
			err = poll_fast_forward(cpu, id, &time, last, clock);
		}
#endif
		if (err == XTENSA_E_ORDER) {
			(*clock)--;
			*end = CpuBatchEnd_ORDER;
			return STD_E_OK;
		}
		if (err != STD_E_OK) {
			return err;
		}
		if (device->tick_now) {
			*end = CpuBatchEnd_DEVICE;
			return STD_E_OK;
		}
	}
	return STD_E_OK;
}

Std_ReturnType cpu_supply_clocks_for(CpuType *cpu, CoreIdType id, uint64 max_clocks, uint64 *clock, uint64 *executed)
{
	const uint64 before = *clock;
	CpuBatchEndType end;
	Std_ReturnType err = STD_E_OK;

	if (!cpu->target_state.device.tick_now) {
		err = run(cpu, id, max_clocks, clock, &end);
	}
	*executed = *clock - before;
	return err;
}

Std_ReturnType cpu_supply_clocks(CoreIdType id, uint64 max_clocks, uint64 *clock, uint64 *executed)
{
	return cpu_supply_clocks_for(&virtual_cpu, id, max_clocks, clock, executed);
}

Std_ReturnType cpu_supply_clocks_in_order(CoreIdType id, uint64 max_clocks, uint64 order_limit, uint64 *clock,
	uint64 *executed, CpuBatchEndType *end)
{
	XtensaDeviceState *device = &virtual_cpu.target_state.device;
	const uint64 before = *clock;
	Std_ReturnType err;

	device->order_limit = order_limit;
	err = run(&virtual_cpu, id, max_clocks, clock, end);
	device->order_limit = UINT64_MAX;
	virtual_cpu.cores[id].core.stop_is_new = FALSE;
	*executed = *clock - before;
	return err;
}

/*
 * The scheduler asks this for cores that are halted. It sees that a core has
 * halted only when a turn of the core ends that way: one that was stopped from
 * outside gets one more turn, in which nothing happens.
 */
std_bool cpu_is_woken(CoreIdType id)
{
	const TargetCoreType *core = &virtual_cpu.cores[id].core;

	return !core->is_halt || core->stop_is_new || (core->event_clock <= core->clock);
}
