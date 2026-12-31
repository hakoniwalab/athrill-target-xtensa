/*
 * See esp32s3_memory.h. The region of the data bus gives up its buffer and
 * uses the one of the instruction bus. Decoded instructions need no notice:
 * they are compared with the bytes in memory (xtensa_memory.c).
 */
#include "esp32s3_memory.h"
#include "cpu.h"
#include "device_state.h"
#include "mpu.h"
#ifdef ATHRILL_ENABLE_JIT
#include "xtensa_jit.h"
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define KIB 1024U
#define FLASH_CODE 0x42000000U
#define FLASH_SIZE (32768U * KIB)

static const struct {
	uint32 data;
	uint32 code;
	uint32 size;
} memories[ESP32S3_SHARED_MEMORIES] = {
	{ 0x3fc88000U, 0x40378000U, 416U * KIB },	/* SRAM 1 */
	{ 0x3ff00000U, 0x40040000U, 128U * KIB },	/* ROM 1 */
	{ 0x3c000000U, FLASH_CODE, FLASH_SIZE },
};

static MpuAddressRegionType *find(uint32 address, uint32 size)
{
	uint32 i;

	for (i = 0U; i < mpu_address_map.dynamic_map_num; i++) {
		MpuAddressRegionType *region = &mpu_address_map.dynamic_map[i];

		if (((region->type == GLOBAL_MEMORY) || (region->type == READONLY_MEMORY)) && (region->data != NULL)
			&& (region->start <= address) && (region->size >= size)
			&& ((address - region->start) <= (region->size - size))) {
			return region;
		}
	}
	return NULL;
}

/* The program may be loaded at either address, but not two different ones. */
static std_bool join(uint8 *code, const uint8 *data, uint32 size, uint32 address)
{
	uint32 i;

	for (i = 0U; i < size; i++) {
		if (code[i] == 0U) {
			code[i] = data[i];
		}
		else if ((data[i] != 0U) && (data[i] != code[i])) {
			printf("ERROR: the program has two values for the byte at 0x%08x\n", address + i);
			return FALSE;
		}
	}
	return TRUE;
}

std_bool esp32s3_share_memory(XtensaDeviceState *device)
{
	uint32 i;

	for (i = 0U; i < ESP32S3_SHARED_MEMORIES; i++) {
		uint32 size = memories[i].size;
		MpuAddressRegionType *data = find(memories[i].data, size);
		MpuAddressRegionType *code = find(memories[i].code, size);
		uint8 *bytes;

		if ((data == NULL) || (code == NULL) || device->shared[i].active) {
			continue;
		}
		if ((data->start != memories[i].data) || (data->size != size)) {
			printf("ERROR: the memory at 0x%08x must be a region of %u KiB of its own\n", memories[i].data, size / KIB);
			return FALSE;
		}
		bytes = code->data + (memories[i].code - code->start);
		if (!join(bytes, data->data, size, memories[i].data)) {
			return FALSE;
		}
		free(data->data);
		data->data = bytes;
		device->shared[i].region = (uint32)(data - mpu_address_map.dynamic_map);
		device->shared[i].active = TRUE;
	}
	return TRUE;
}

void esp32s3_release_memory(XtensaDeviceState *device)
{
	uint32 i;

	for (i = 0U; i < ESP32S3_SHARED_MEMORIES; i++) {
		if (device->shared[i].active) {
			mpu_address_map.dynamic_map[device->shared[i].region].data = NULL;
			device->shared[i].active = FALSE;
		}
	}
}

std_bool esp32s3_device_write(uint32 address, const void *data, uint32 size)
{
	const MpuAddressRegionType *region = find(address, size);

	if ((region == NULL) || ((region->type == READONLY_MEMORY) && ((address - FLASH_CODE) >= FLASH_SIZE))) {
		return FALSE;
	}
	memcpy(region->data + (address - region->start), data, size);
#ifdef ATHRILL_ENABLE_JIT
	xtensa_jit_written(&virtual_cpu.target_state.device, region->data + (address - region->start), size);
#endif
	return TRUE;
}
