/*
 * What athrill-device needs of the simulator: the memory map, interrupts,
 * the clock, the configuration and the console.
 */
#ifndef ATHRILL_XTENSA_TARGET_HOST_H
#define ATHRILL_XTENSA_TARGET_HOST_H

#include "athrill_device_if.h"
#include "device_state.h"
#include "std_errno.h"

extern const AthrillDeviceTargetOps xtensa_host_ops;

sint32 xtensa_host_mmio_register(void *context, uint64 address, uint64 size,
	const AthrillDeviceMmioOps *ops, void *instance, AthrillDeviceMmioToken *token);
/* A string of the device configuration, without printing it */
Std_ReturnType xtensa_host_config_string(const XtensaDeviceState *device, const char *key, char **value);

#endif
