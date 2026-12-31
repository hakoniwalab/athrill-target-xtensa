#ifndef ATHRILL_XTENSA_CPU_CONFIG_H
#define ATHRILL_XTENSA_CPU_CONFIG_H

#include "std_types.h"
#include "device_state.h"

#define CPU_CONFIG_CORE_NUM 2	/* the most; option -c has the number that run */
#define CPU_CONFIG_CORE_ID_0 0
#define ATHRILL_TARGET_CPU_CONTEXT	/* CpuType has the TargetCpuStateType of device_state.h */
#define ATHRILL_TARGET_DEVICE_CONTEXT	/* and DeviceClockType a pointer to its TargetDeviceState */

/*
 * The most instructions between two looks at the devices (src/cpu/exec/xtensa_batch.c). With two cores
 * ATHRILL_TARGET_CORE_ROUND_CLOCKS is also how many clocks late one may see what the other one writes.
 */
#define ATHRILL_TARGET_BATCH_CLOCKS 1024U
#define ATHRILL_TARGET_CORE_ROUND_CLOCKS 1024U
#define ATHRILL_TARGET_MULTI_CORE_BATCH
#define ATHRILL_TARGET_POLL_FAST_FORWARD_MULTI_CORE

#endif
