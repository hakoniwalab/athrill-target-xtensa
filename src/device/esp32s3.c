/*
 * See esp32s3.h. The specifications are in athrill-device,
 * docs/design/state/esp32s3-intmtx.md and esp32s3-core1.md.
 */
#include "esp32s3.h"
#include "cpu.h"
#include "cpuemu_ops.h"
#include "target_host.h"
#include "xtensa_exec.h"

/* TRM, "Interrupt Matrix" and "System Registers" */
#define MATRIX 0x600c2000U
#define MATRIX_SIZE 0x1000U
#define FROM_CPU 0x600c0030U
#define FROM_CPU_SIZE 0x10U
#define CORE1_CONTROL 0x600c0000U
#define CORE1_CONTROL_SIZE 8U

static void update_lines(const XtensaDeviceState *device)
{
	uint32 i;

	for (i = 0U; (i < virtual_cpu.core_id_num) && (i < ATHRILL_ESP32S3_CORES); i++) {
		xtensa_set_lines(&virtual_cpu.cores[i].core, athrill_esp32s3_intmtx_lines(&device->intmtx, i));
	}
}

/* A core runs when neither its own control nor the RTC controller holds it. */
static void update_stop(XtensaDeviceState *device, uint32 core)
{
	std_bool stands = (core == 1U) && (athrill_esp32s3_core1_mode(&device->core1) != ATHRILL_ESP32S3_CORE1_RUNS);

	if (core < virtual_cpu.core_id_num) {
		xtensa_stop(&virtual_cpu.cores[core].core, stands || device->stalled[core]);
	}
}

/* The cores may be ahead of it (src/cpu/exec/xtensa_batch.c). */
static uint64 present_cycle(const XtensaDeviceState *device)
{
	return xtensa_cpu_clock_cycles(&device->cpu_clock, cpuemu_get_clock());
}

static void update_core1(XtensaDeviceState *device, AthrillEsp32s3Core1Mode before)
{
	AthrillEsp32s3Core1Mode mode = athrill_esp32s3_core1_mode(&device->core1);
	TargetCoreType *core;

	if ((mode == before) || (virtual_cpu.core_id_num < 2U)) {
		return;
	}
	core = &virtual_cpu.cores[1].core;
	if (before == ATHRILL_ESP32S3_CORE1_RESET) {
		xtensa_reset(core, present_cycle(device));
		update_lines(device);
	}
	update_stop(device, 1U);
}

/* The devices have a tick before the cores have their cycle of this clock. */
static uint64 cycle_before(const XtensaDeviceState *device)
{
	uint64 clock = cpuemu_get_clock();

	return xtensa_cpu_clock_cycles(&device->cpu_clock, (clock > device->cpu_clock.clock) ? (clock - 1U) : clock);
}

static uint32 matrix_window(uint64 address, uint32 *offset)
{
	if (address >= MATRIX) {
		*offset = (uint32)address - MATRIX;
		return 0U;
	}
	*offset = (uint32)address - FROM_CPU;
	return 1U;
}

static sint32 read_matrix(void *instance, uint64 address, uint32 size, uint64 *value)
{
	const XtensaDeviceState *device = instance;
	uint32 offset;
	uint32 window = matrix_window(address, &offset);
	uint32 data = 0U;
	sint32 result = athrill_esp32s3_intmtx_read(&device->intmtx, window, offset, size, &data);

	*value = data;
	return result;
}

static sint32 write_matrix(void *instance, uint64 address, uint32 size, uint64 value)
{
	XtensaDeviceState *device = instance;
	uint32 offset;
	uint32 window = matrix_window(address, &offset);
	sint32 result = athrill_esp32s3_intmtx_write(&device->intmtx, window, offset, size, (uint32)value);

	update_lines(device);
	return result;
}

static sint32 read_core1(void *instance, uint64 address, uint32 size, uint64 *value)
{
	const XtensaDeviceState *device = instance;
	uint32 data = 0U;
	sint32 result = athrill_esp32s3_core1_read(&device->core1, (uint32)address - CORE1_CONTROL, size, &data);

	*value = data;
	return result;
}

static sint32 write_core1(void *instance, uint64 address, uint32 size, uint64 value)
{
	XtensaDeviceState *device = instance;
	AthrillEsp32s3Core1Mode before = athrill_esp32s3_core1_mode(&device->core1);
	sint32 result = athrill_esp32s3_core1_write(&device->core1, (uint32)address - CORE1_CONTROL, size, (uint32)value);

	update_core1(device, before);
	return result;
}

static const AthrillDeviceMmioOps matrix_ops = {
	ATHRILL_DEVICE_ABI_MAJOR, ATHRILL_DEVICE_ABI_MINOR, sizeof(AthrillDeviceMmioOps), read_matrix, write_matrix
};
static const AthrillDeviceMmioOps core1_ops = {
	ATHRILL_DEVICE_ABI_MAJOR, ATHRILL_DEVICE_ABI_MINOR, sizeof(AthrillDeviceMmioOps), read_core1, write_core1
};

std_bool esp32s3_init(XtensaDeviceState *device)
{
	AthrillDeviceMmioToken token;

	return (xtensa_host_mmio_register(device, MATRIX, MATRIX_SIZE, &matrix_ops, device, &token) == 0)
		&& (xtensa_host_mmio_register(device, FROM_CPU, FROM_CPU_SIZE, &matrix_ops, device, &token) == 0)
		&& (xtensa_host_mmio_register(device, CORE1_CONTROL, CORE1_CONTROL_SIZE, &core1_ops, device, &token) == 0);
}

void esp32s3_reset(XtensaDeviceState *device)
{
	athrill_esp32s3_intmtx_reset(&device->intmtx);
	athrill_esp32s3_core1_reset(&device->core1);
	update_lines(device);
	update_stop(device, 0U);
	update_stop(device, 1U);
}

void esp32s3_reset_core(XtensaDeviceState *device, uint32 core)
{
	if (core < virtual_cpu.core_id_num) {
		xtensa_reset(&virtual_cpu.cores[core].core, cycle_before(device));
		update_lines(device);
		update_stop(device, core);
	}
}

void esp32s3_stall(XtensaDeviceState *device, uint32 core, std_bool stall)
{
	device->stalled[core] = stall;
	update_stop(device, core);
}

void esp32s3_set_source(XtensaDeviceState *device, uint32 source, std_bool level)
{
	athrill_esp32s3_intmtx_set_source(&device->intmtx, source, level);
	update_lines(device);
}

std_bool esp32s3_source(const XtensaDeviceState *device, uint32 source)
{
	return ((device->intmtx.src[source / 32U] >> (source % 32U)) & 1U) != 0U;
}
