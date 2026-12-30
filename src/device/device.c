/*
 * The target's devices. There are none yet beside the timers in the cores
 * (xtensa_exception.c) and the console of the memory map (mpu_config.c).
 */
#include "cpu.h"
#include "cpu_config_ops.h"
#include "cpuemu_ops.h"
#include "machine/machine_state.h"
#include "mpu.h"
#include "std_device_ops.h"
#include "std_errno.h"
#include "xtensa_exec.h"
#include <stdio.h>
#include <stdlib.h>

/* At the end of a run: two runs that did the same have the same numbers. */
static void print_instructions(void)
{
	FILE *stream = xtensa_diagnostics();
	const CpuType *cpu = &virtual_cpu;
	uint32 i;

	for (i = 0U; i < cpu->core_id_num; i++) {
		fprintf(stream, "XTENSA: core %u: %llu instructions\n", i,
			(unsigned long long)cpu->cores[i].core.instructions);
	}
	(void)fflush(stream);
}

/* DEVICE_CONFIG_XTENSA_INSTRUCTIONS 1 */
static void count_instructions(XtensaDeviceState *device)
{
	uint32 on = 0U;

	if (device->print_instructions
		|| (cpuemu_get_devcfg_value("DEVICE_CONFIG_XTENSA_INSTRUCTIONS", &on) != STD_E_OK) || (on == 0U)) {
		return;
	}
	device->print_instructions = TRUE;
	if (xtensa_is_process()) {
		(void)atexit(print_instructions);
	}
}

#ifdef ATHRILL_TARGET_SUPPORTS_MULTI_INSTANCE
int target_machine_validate_config(void *machine, void *process_state_plugin)
{
	(void)machine;
	(void)process_state_plugin;
	return 0;
}

/* The run of one of several machines is over: the others go on without it. */
void target_machine_finish(void)
{
	if (virtual_cpu.target_state.device.print_instructions) {
		print_instructions();
	}
}

void target_machine_destroy(void)
{
	xtensa_cpu_destroy();
}
#endif

void device_init(CpuType *cpu, DeviceClockType *clock)
{
	clock->target_device = &cpu->target_state.device;
	clock->clock = 0U;
	clock->intclock = 0U;
	clock->min_intr_interval = DEVICE_CLOCK_MAX_INTERVAL;
	clock->can_skip_clock = TRUE;
	clock->is_halt = FALSE;
	count_instructions(&cpu->target_state.device);
}

void device_reset(CpuType *cpu, DeviceClockType *clock)
{
	device_init(cpu, clock);
}

void device_supply_clock(DeviceClockType *clock)
{
	CpuType *cpu = &virtual_cpu;
	uint32 i;

	clock->can_skip_clock = TRUE;
	clock->min_intr_interval = DEVICE_CLOCK_MAX_INTERVAL;
	for (i = 0U; i < cpu->core_id_num; i++) {
		TargetCoreType *core = &cpu->cores[i].core;
		uint64 interval;

		core->clock = clock->clock;
		interval = (core->event_clock > core->clock) ? (core->event_clock - core->clock) : 1U;
		if (interval < clock->min_intr_interval) {
			clock->min_intr_interval = interval;
		}
	}
}

void device_get_clock(DeviceClockType *clock)
{
	(void)clock;
}

void device_raise_int(uint16 intno)
{
	(void)intc_raise_intr(intno);
}

/* No interrupt reaches a core yet. */
int intc_raise_intr(uint32 intno)
{
	(void)intno;
	return STD_E_INVALID;
}
