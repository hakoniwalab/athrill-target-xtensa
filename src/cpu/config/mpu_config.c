/*
 * The memory map's fixed part. ROM and RAM come from memory.txt.
 *
 * Without a Devicetree the only device is a console at the address of the
 * ESP32-S3's UART0: a byte written to its FIFO is printed,
 * and every register reads as zero, so that the FIFO is always empty.
 */
#include "mpu.h"
#include "cpu_config.h"
#include "concrete_executor/target/dbg_target_serial.h"

#define CONSOLE_ADDR 0x60000000U
#define CONSOLE_SIZE 0x1000U
#define CONSOLE_FIFO 0U

static uint8 console_data[CONSOLE_SIZE];

static Std_ReturnType console_get32(MpuAddressRegionType *region, CoreIdType core_id, AthrillAddrType addr, uint32 *data)
{
	(void)region;
	(void)core_id;
	(void)addr;
	*data = 0U;
	return STD_E_OK;
}

static Std_ReturnType console_get16(MpuAddressRegionType *region, CoreIdType core_id, AthrillAddrType addr, uint16 *data)
{
	uint32 value;

	(void)console_get32(region, core_id, addr, &value);
	*data = (uint16)value;
	return STD_E_OK;
}

static Std_ReturnType console_get8(MpuAddressRegionType *region, CoreIdType core_id, AthrillAddrType addr, uint8 *data)
{
	uint32 value;

	(void)console_get32(region, core_id, addr, &value);
	*data = (uint8)value;
	return STD_E_OK;
}

static Std_ReturnType console_put8(MpuAddressRegionType *region, CoreIdType core_id, AthrillAddrType addr, uint8 data)
{
	(void)core_id;
	if ((addr - region->start) == CONSOLE_FIFO) {
		(void)dbg_serial_putchar(0U, data);
	}
	return STD_E_OK;
}

static Std_ReturnType console_put16(MpuAddressRegionType *region, CoreIdType core_id, AthrillAddrType addr, uint16 data)
{
	return console_put8(region, core_id, addr, (uint8)data);
}

static Std_ReturnType console_put32(MpuAddressRegionType *region, CoreIdType core_id, AthrillAddrType addr, uint32 data)
{
	return console_put8(region, core_id, addr, (uint8)data);
}

/* A device has no memory to point at: every access goes through the operations. */
static Std_ReturnType console_get_pointer(MpuAddressRegionType *region, CoreIdType core_id, AthrillAddrType addr, uint8 **data)
{
	(void)region;
	(void)core_id;
	(void)addr;
	(void)data;
	return STD_E_SEGV;
}

static MpuAddressRegionOperationType console_ops = {
	.get_data8 = console_get8,
	.get_data16 = console_get16,
	.get_data32 = console_get32,
	.put_data8 = console_put8,
	.put_data16 = console_put16,
	.put_data32 = console_put32,
	.get_pointer = console_get_pointer,
};

ATHRILL_MPU_MAP_DEFINITION = {
	.dynamic_map_num = 0,
	.dynamic_map = NULL,
	.map = {
		[MPU_ADDRESS_REGION_INX_SERIAL] = {
			.type = DEVICE,
			.is_malloc = FALSE,
			.permission = MPU_ADDRESS_REGION_PERM_ALL,
			.start = CONSOLE_ADDR,
			.size = CONSOLE_SIZE,
			.mask = MPU_ADDRESS_REGION_MASK_ALL,
			.data = console_data,
			.ops = &console_ops,
		},
	},
};
