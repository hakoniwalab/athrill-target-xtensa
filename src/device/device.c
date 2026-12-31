/*
 * The target's devices: the board of the Devicetree (device_tree.c). Without
 * one there are the timers in the cores (xtensa_exception.c) and the console
 * of the memory map (mpu_config.c), and both cores start together.
 */
#include "cpu.h"
#include "cpu_config_ops.h"
#include "cpuemu_ops.h"
#include "device_tree.h"
#include "esp32s3_bluetooth.h"
#include "athrill_device_if.h"
#include "machine/machine_state.h"
#include "mpu.h"
#include "std_device_ops.h"
#include "std_errno.h"
#include "xtensa_exec.h"
#ifdef ATHRILL_ENABLE_JIT
#include "xtensa_jit.h"
#endif
#include <string.h>
#include "esp32s3.h"
#include "xtensa_state.h"
#ifdef ATHRILL_TARGET_SUPPORTS_MULTI_INSTANCE
#include "target_console_input.h"
#endif
#include <stdio.h>
#include <stdlib.h>

#ifdef ATHRILL_TARGET_HAS_STATE
static void cpu_clock_state(XtensaCpuClock *cpu, const AthrillStateIo *io)
{
	uint32 period = ATHRILL_STATE_U32(io, cpu, period, UINT32_MAX);
	uint32 step = ATHRILL_STATE_U32(io, cpu, step, UINT32_MAX);
	uint32 part = ATHRILL_STATE_U32(io, cpu, part, UINT32_MAX);

	if ((period == 0U) ? ((step != 0U) || (part != 0U)) : ((step == 0U) || (step >= period) || (part >= period))) {
		io->refuse(io->context, "a clock of the CPU that cannot be");
	}
	ATHRILL_STATE_U64(io, cpu, clock);
	ATHRILL_STATE_U64(io, cpu, cycles);
	ATHRILL_STATE_U64(io, cpu, behind);
	ATHRILL_STATE_BOOL(io, cpu, warned);
}

/* What the devices asked for or said, and the next clock looks at */
static void device_requests_state(XtensaDeviceState *device, const AthrillStateIo *io)
{
	uint32 i;

	ATHRILL_STATE_BOOL(io, device, tick_now);
	ATHRILL_STATE_BOOL(io, device, can_skip);
	ATHRILL_STATE_U64(io, device, next_tick);
	ATHRILL_STATE_BOOL(io, device, reset_system);
	for (i = 0U; i < ATHRILL_ESP32S3_CORES; i++) {
		ATHRILL_STATE_BOOL(io, device, reset_core[i]);
	}
}

void target_cpu_state(const AthrillStateParts *parts)
{
	CpuType *cpu = &virtual_cpu;
	XtensaDeviceState *device = &cpu->target_state.device;
	const AthrillStateIo *io;
	uint32 i;

	if (parts->mode == ATHRILL_STATE_LOADED) {
#ifdef ATHRILL_ENABLE_JIT
		xtensa_jit_clear(device);
#endif
		cpu->current_core = &cpu->cores[0];
		for (i = 0U; i < cpu->core_id_num; i++) {
			xtensa_core_loaded(&cpu->cores[i].core, athrill_esp32s3_intmtx_lines(&device->intmtx, i));
		}
		return;
	}
	io = parts->begin(parts->context, "cpu", "", "xtensa-lx7", 2U);
	if (io != NULL) {
		if ((io->mode == ATHRILL_STATE_ASK) && device->failed) {
			io->refuse(io->context, "a device has failed");
		}
		for (i = 0U; i < cpu->core_id_num; i++) {
			xtensa_core_state(&cpu->cores[i].core, io);
		}
		cpu_clock_state(&device->cpu_clock, io);
		device_requests_state(device, io);
		if (io->mode == ATHRILL_STATE_SAVE) {	/* it depends on what the cores have decoded */
			mpu_address_map.write_hint = 0U;
		}
		parts->end(parts->context);
	}
	io = parts->begin(parts->context, "interrupt-controller", "", "espressif,esp32s3-intmtx", 1U);
	if (io != NULL) {
		athrill_esp32s3_intmtx_fields(&device->intmtx, io);
		parts->end(parts->context);
	}
	io = parts->begin(parts->context, "core-control", "", "espressif,esp32s3-core1", 1U);
	if (io != NULL) {
		athrill_esp32s3_core1_fields(&device->core1, io);
		parts->end(parts->context);
	}
	if (device->bluetooth != NULL) {
		io = parts->begin(parts->context, "bluetooth", "", "esp32s3-bluetooth", 1U);
		if (io != NULL) {
			io->disk(io->context, BLUETOOTH_ELF, device->bluetooth->path);
			parts->end(parts->context);
		}
	}
}

void target_device_state(const AthrillStateParts *parts)
{
	XtensaDeviceState *device = &virtual_cpu.target_state.device;
	XtensaCpuClock cpu_clock = device->cpu_clock;

	if (device->runtime != NULL) {
		athrill_device_state(device->runtime, parts);
		/* The SYSTEM model tells its clock again. That would begin a new cycle. */
		device->cpu_clock = cpu_clock;
	}
}
#endif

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

#if !defined(ATHRILL_ENABLE_JIT) || !defined(XTENSA_DEVICE_TICK_SKIP) || !defined(ATHRILL_ENABLE_POLL_FAST_FORWARD)
/* The run goes on, but slower than the user expects. */
static void warn_not_built(const char *setting, const char *option)
{
	uint32 value = 0U;

	if (cpuemu_get_devcfg_value(setting, &value) == STD_E_OK && value == 1U) {
		fprintf(xtensa_diagnostics(), "WARNING: %s has no effect: this athrill3 was built without -D%s=ON\n", setting, option);
	}
}
#endif

#ifdef ATHRILL_ENABLE_POLL_FAST_FORWARD
static void report_poll(void)
{
	athrill_poll_fast_forward_report(&virtual_cpu.poll_fast_forward, xtensa_is_process() ? stderr : xtensa_diagnostics());
}
#endif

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
	const XtensaDeviceState *device = &virtual_cpu.target_state.device;

	if (device->print_instructions) {
		print_instructions();
	}
#ifdef ATHRILL_ENABLE_POLL_FAST_FORWARD
	report_poll();
#endif
	if (device->runtime != NULL) {
		athrill_device_finish(device->runtime);
	}
}

void target_machine_destroy(void)
{
	xtensa_board_destroy();
	xtensa_cpu_destroy();
	free(virtual_cpu.target_state.device.bluetooth);
	esp32s3_release_memory(&virtual_cpu.target_state.device);
}

std_bool target_console_input_supported(void)
{
	return virtual_cpu.target_state.device.runtime != NULL;
}

/* The UART gets the characters with console_read (target_host.c), when it has room. */
void target_console_input_arrived(void)
{
	XtensaDeviceState *device = &virtual_cpu.target_state.device;

	device->tick_now = TRUE;
	(void)athrill_device_console_arrived(device->runtime, 0U);
}
#endif

void device_init(CpuType *cpu, DeviceClockType *clock)
{
	XtensaDeviceState *device = &cpu->target_state.device;

	clock->target_device = device;
	clock->clock = 0U;
	clock->intclock = 0U;
	clock->min_intr_interval = DEVICE_CLOCK_MAX_INTERVAL;
	clock->can_skip_clock = TRUE;
	clock->is_halt = FALSE;
	memset(&device->cpu_clock, 0, sizeof(device->cpu_clock));
	device->order_limit = UINT64_MAX;
	device->machine = athrill_current_thread_machine();
#ifdef ATHRILL_TARGET_SUPPORTS_MULTI_INSTANCE
	(void)snprintf(device->machine_index, sizeof(device->machine_index), "%u", athrill_machine_index(device->machine));
#endif
	count_instructions(device);
#ifdef ATHRILL_ENABLE_POLL_FAST_FORWARD
	if (cpu->poll_fast_forward.enabled && xtensa_is_process()) {
		(void)atexit(report_poll);
	}
#else
	warn_not_built("DEVICE_CONFIG_POLL_FAST_FORWARD", "ATHRILL_ENABLE_POLL_FAST_FORWARD");
#endif
#ifdef ATHRILL_ENABLE_JIT
	xtensa_jit_init(device);
#else
	warn_not_built("DEVICE_CONFIG_XTENSA_JIT", "ATHRILL_ENABLE_JIT");
#endif
#ifndef XTENSA_DEVICE_TICK_SKIP
	warn_not_built(ATHRILL_DEVICE_TICK_SKIP_HOST_VALUE, "ATHRILL_DEVICE_ENABLE_TICK_SKIP");
#endif
	if (!esp32s3_share_memory(device)) {
		xtensa_device_fail(device);
		return;
	}
	if (device->runtime == NULL) {
		xtensa_board_build(device);
		if (!device->failed && !esp32s3_bluetooth_init(device)) {
			xtensa_device_fail(device);
		}
	}
	else {
		esp32s3_reset(device);
		device->tick_now = TRUE;
		if (athrill_device_reset(device->runtime) != 0) {
			xtensa_device_fail(device);
		}
	}
}

void device_reset(CpuType *cpu, DeviceClockType *clock)
{
	device_init(cpu, clock);
}

/* What the RTC controller or a watchdog asked for. The clock goes on, and so does what RAM has. */
static void apply_reset(XtensaDeviceState *device, uint64 clock)
{
	std_bool system = device->reset_system;
	uint64 cycles = xtensa_cpu_clock_cycles(&device->cpu_clock, clock);
	uint32 i;

	device->reset_system = FALSE;
	if (!system) {
		for (i = 0U; i < ATHRILL_ESP32S3_CORES; i++) {
			if (device->reset_core[i]) {
				device->reset_core[i] = FALSE;
				if (i == 0U && device->bluetooth != NULL) {
					esp32s3_bluetooth_restart(device);
				}
				esp32s3_reset_core(device, i);
			}
		}
		return;
	}
	memset(device->reset_core, 0, sizeof(device->reset_core));
	for (i = 0U; i < virtual_cpu.core_id_num; i++) {
		xtensa_reset(&virtual_cpu.cores[i].core, cycles);
	}
	esp32s3_reset(device);
	device->tick_now = TRUE;
	if (athrill_device_reset(device->runtime) != 0) {
		xtensa_device_fail(device);
	}
}

/* A core that is ahead in its round (xtensa_batch.c) stays there: CCOUNT never goes back. */
static void set_core_clock(TargetCoreType *core, uint64 cycles)
{
	if (core->clock < cycles) {
		core->clock = cycles;
	}
}

/* The cores have fewer cycles than the machine has clocks. */
static void supply_slower_cores(DeviceClockType *clock)
{
	XtensaDeviceState *device = clock->target_device;
	std_bool begins;
	uint64 cycles;
	uint32 i;

	(void)xtensa_cpu_clock_advance(&device->cpu_clock, clock->clock);
	begins = xtensa_cpu_clock_begins(&device->cpu_clock);
	cycles = device->cpu_clock.cycles;

	for (i = 0U; i < virtual_cpu.core_id_num; i++) {
		TargetCoreType *core = &virtual_cpu.cores[i].core;
		uint64 interval = 1U;

		set_core_clock(core, cycles);
		core->event_test = begins ? cycles : UINT64_MAX;
		if (core->event_clock > cycles) {
			interval = xtensa_cpu_clock_until(&device->cpu_clock, core->event_clock - cycles);
		}
		if (interval < clock->min_intr_interval) {
			clock->min_intr_interval = interval;
		}
	}
}

void device_supply_clock(DeviceClockType *clock)
{
	CpuType *cpu = &virtual_cpu;
	XtensaDeviceState *device = clock->target_device;
	uint64 cycles;
	uint32 i;

	clock->can_skip_clock = TRUE;
	clock->min_intr_interval = DEVICE_CLOCK_MAX_INTERVAL;
	if (device->runtime != NULL) {
		/* What another machine has sent since the last tick may come before next_tick. */
		if (device->tick_now || device->has_bus || (clock->clock >= device->next_tick)) {
			xtensa_board_tick(device, clock->clock);	/* may raise interrupts: before the cores */
			if (device->reset_system || device->reset_core[0] || device->reset_core[1]) {
				apply_reset(device, clock->clock);
			}
		}
		clock->can_skip_clock = device->can_skip;
		if (device->next_tick != UINT64_MAX) {
			clock->min_intr_interval = device->next_tick - clock->clock;
		}
		if (device->cpu_clock.period != 0U) {
			supply_slower_cores(clock);
			return;
		}
	}
	cycles = clock->clock - device->cpu_clock.behind;
	for (i = 0U; i < cpu->core_id_num; i++) {
		TargetCoreType *core = &cpu->cores[i].core;
		uint64 interval;

		set_core_clock(core, cycles);
		core->event_test = cycles;
		interval = (core->event_clock > cycles) ? (core->event_clock - cycles) : 1U;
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
