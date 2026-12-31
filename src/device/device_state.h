/*
 * What belongs to one machine beside its cores: there may be several in one
 * process, so nothing that changes is a global variable.
 */
#ifndef ATHRILL_XTENSA_DEVICE_STATE_H
#define ATHRILL_XTENSA_DEVICE_STATE_H

#include "std_types.h"
#include "athrill_esp32s3_core1.h"
#include "athrill_esp32s3_intmtx.h"
#include "athrill_machine_thread.h"
#include "xtensa_cpu_clock.h"
#include "esp32s3_memory.h"
#include <stdio.h>

#define MAX_REGISTER_WINDOWS 64U
#define MAX_HOST_VALUES 32U
#define MAX_PLUGINS 32U
#define MAX_PLUGIN_MAPPING 1024U

/* Registers of a model, at an address of the memory map */
typedef struct {
	const struct AthrillDeviceMmioOps *ops;
	void *instance;
	uint32 region;
	std_bool active;
} RegisterWindow;

typedef struct {
	char key[64];
	char value[32];
} NumericHostValue;

typedef struct TargetDeviceState {
	std_bool failed;		/* the devices could not be made: the core asks for it */
	std_bool print_instructions;
	struct XtensaJitState *jit;
	struct XtensaBluetooth *bluetooth;	/* the companion ROM's entries, when configured */
	void *machine;
	char machine_index[12];
	/* The board of the Devicetree; NULL: there is none */
	struct AthrillDeviceRuntime *runtime;
	std_bool destroy_registered;
	std_bool has_plugins;
	std_bool has_bus;		/* to other machines */
	std_bool tick_now;		/* something has changed: the devices need a tick at the next clock */
#ifdef ATHRILL_ENABLE_POLL_FAST_FORWARD
	std_bool poll_stop;		/* a stable read: look for a loop in this batch */
	std_bool live_read;		/* a read outside host memory without a promise of stability */
#endif
	std_bool can_skip;		/* what they said last */
	uint64 next_tick;		/* the clock of their next event */
	std_bool reset_system;		/* a device asked for it: at the next clock */
	std_bool reset_core[ATHRILL_ESP32S3_CORES];
	std_bool stalled[ATHRILL_ESP32S3_CORES];	/* by the RTC controller */
	XtensaCpuClock cpu_clock;
	uint64 order_limit;		/* no access to a device after this clock: another core comes first */
	RegisterWindow windows[MAX_REGISTER_WINDOWS];
	NumericHostValue numeric_values[MAX_HOST_VALUES];
	uint32 numeric_value_count;
	char plugin_mappings[MAX_PLUGINS][MAX_PLUGIN_MAPPING];
	SharedMemory shared[ESP32S3_SHARED_MEMORIES];
	/* The parts of the chip that are close to the cores */
	AthrillEsp32s3Intmtx intmtx;
	AthrillEsp32s3Core1 core1;
} XtensaDeviceState;

typedef struct {
	XtensaDeviceState device;
} TargetCpuStateType;

/* FALSE: the machine is one of several of a process, which goes on after it. */
static inline std_bool xtensa_is_process(void)
{
#ifdef ATHRILL_TARGET_SUPPORTS_MULTI_INSTANCE
	return athrill_machine_is_process(athrill_current_thread_machine()) != 0;
#else
	return TRUE;
#endif
}

/* Where the simulator's own lines of this machine go */
static inline FILE *xtensa_diagnostics(void)
{
#ifdef ATHRILL_TARGET_SUPPORTS_MULTI_INSTANCE
	if (!xtensa_is_process()) {
		return athrill_machine_diagnostics(athrill_current_thread_machine());
	}
#endif
	return stdout;
}

#endif
