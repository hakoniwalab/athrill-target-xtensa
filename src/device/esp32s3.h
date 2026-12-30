/*
 * The interrupt matrix of the ESP32-S3 and its control of core 1. The models
 * are athrill-device's, these functions connect them to the cores.
 */
#ifndef ATHRILL_XTENSA_ESP32S3_H
#define ATHRILL_XTENSA_ESP32S3_H

#include "device_state.h"

/* Maps the registers. FALSE: the memory map has no room. */
std_bool esp32s3_init(XtensaDeviceState *device);
/* Core 0 starts again at the reset vector; the devices and core 1 go on. */
void esp32s3_reset_core(XtensaDeviceState *device, uint32 core);
void esp32s3_stall(XtensaDeviceState *device, uint32 core, std_bool stall);
/* Core 1 waits until core 0 starts it. */
void esp32s3_reset(XtensaDeviceState *device);
/* The level of an interrupt source, 0 to 98 */
void esp32s3_set_source(XtensaDeviceState *device, uint32 source, std_bool level);
std_bool esp32s3_source(const XtensaDeviceState *device, uint32 source);

#endif
