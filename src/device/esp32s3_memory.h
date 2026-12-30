/*
 * Memory of the ESP32-S3 that has two addresses, one for each bus: SRAM 1,
 * ROM 1 and the window of the flash (TRM 4.3.2 and 4.3.3).
 */
#ifndef ATHRILL_XTENSA_ESP32S3_MEMORY_H
#define ATHRILL_XTENSA_ESP32S3_MEMORY_H

#include "std_types.h"

/* The bytes from data_address on, as regions of the memory map */
typedef struct {
	uint32 region;
	std_bool active;
} SharedMemory;

#define ESP32S3_SHARED_MEMORIES 3U

struct TargetDeviceState;
/*
 * Joins what memory.txt has at both addresses. With one of the two there is
 * nothing to join. FALSE: it cannot be done, and the reason is printed.
 */
std_bool esp32s3_share_memory(struct TargetDeviceState *device);
/* Before the core frees the memory map */
void esp32s3_release_memory(struct TargetDeviceState *device);
/*
 * A model writes: to RAM, or to the window of the flash, which a core can
 * only read. FALSE without a change: it is neither.
 */
std_bool esp32s3_device_write(uint32 address, const void *data, uint32 size);

#endif
