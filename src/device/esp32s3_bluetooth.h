#ifndef ATHRILL_ESP32S3_BLUETOOTH_H
#define ATHRILL_ESP32S3_BLUETOOTH_H

#include "device_state.h"

#define BLUETOOTH_ELF "DEVICE_CONFIG_ESP32_BLUETOOTH_ELF"
#define BLUETOOTH_FUNCTIONS 10U

typedef struct {
	uint32 pc;
	uint32 address;
	uint32 size;		/* 0: the ELF has only symbols */
	uint8 bytes[16];
} BluetoothEntry;

typedef struct XtensaBluetooth {
	const char *path;
	uint32 count;
	BluetoothEntry entries[BLUETOOTH_FUNCTIONS];
} XtensaBluetooth;

std_bool esp32s3_bluetooth_init(XtensaDeviceState *device);
void esp32s3_bluetooth_restart(XtensaDeviceState *device);

#endif
