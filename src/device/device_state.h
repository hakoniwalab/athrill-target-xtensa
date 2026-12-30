/*
 * What belongs to one machine beside its cores: there may be several in one
 * process, so nothing that changes is a global variable.
 */
#ifndef ATHRILL_XTENSA_DEVICE_STATE_H
#define ATHRILL_XTENSA_DEVICE_STATE_H

#include "std_types.h"
#include "athrill_machine_thread.h"
#include <stdio.h>

typedef struct TargetDeviceState {
	std_bool failed;		/* the devices could not be made: the core asks for it */
	std_bool print_instructions;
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
