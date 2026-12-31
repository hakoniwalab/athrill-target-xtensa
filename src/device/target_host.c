/*
 * See target_host.h. A write to a model's register, and a read that a model
 * reports with end_batch, bring a tick of the devices at the next clock. An
 * other read does not. Plugins may not report them: with one, every read does.
 */
#include "target_host.h"
#include "bus.h"
#include "concrete_executor/target/dbg_target_serial.h"
#include "cpu.h"
#include "cpuemu_ops.h"
#include "esp32s3.h"
#include "esp32s3_memory.h"
#include "mpu.h"
#ifdef ATHRILL_ENABLE_JIT
#include "xtensa_jit.h"
#endif
#ifdef ATHRILL_TARGET_SUPPORTS_MULTI_INSTANCE
#include "machine/machine_state.h"
#include "target_console_input.h"
#endif
#include <stdlib.h>
#include <string.h>

static Std_ReturnType get(const MpuAddressRegionType *region, AthrillAddrType address, uint32 size, uint64 *value)
{
	const RegisterWindow *window = (const RegisterWindow *)region->data;
	XtensaDeviceState *device = &virtual_cpu.target_state.device;

	*value = 0U;
	if (device->has_plugins) {
		device->tick_now = TRUE;
	}
	return (window->active && (window->ops->read(window->instance, address, size, value) == 0)) ? STD_E_OK : STD_E_INVALID;
}

static Std_ReturnType put(const MpuAddressRegionType *region, AthrillAddrType address, uint32 size, uint64 value)
{
	const RegisterWindow *window = (const RegisterWindow *)region->data;

	virtual_cpu.target_state.device.tick_now = TRUE;
	return (window->active && (window->ops->write(window->instance, address, size, value) == 0)) ? STD_E_OK : STD_E_INVALID;
}

static Std_ReturnType get8(MpuAddressRegionType *region, CoreIdType core_id, AthrillAddrType address, uint8 *data)
{
	uint64 value;
	Std_ReturnType result = get(region, address, sizeof(*data), &value);

	(void)core_id;
	*data = (uint8)value;
	return result;
}

static Std_ReturnType get16(MpuAddressRegionType *region, CoreIdType core_id, AthrillAddrType address, uint16 *data)
{
	uint64 value;
	Std_ReturnType result = get(region, address, sizeof(*data), &value);

	(void)core_id;
	*data = (uint16)value;
	return result;
}

static Std_ReturnType get32(MpuAddressRegionType *region, CoreIdType core_id, AthrillAddrType address, uint32 *data)
{
	uint64 value;
	Std_ReturnType result = get(region, address, sizeof(*data), &value);

	(void)core_id;
	*data = (uint32)value;
	return result;
}

static Std_ReturnType put8(MpuAddressRegionType *region, CoreIdType core_id, AthrillAddrType address, uint8 data)
{
	(void)core_id;
	return put(region, address, sizeof(data), data);
}

static Std_ReturnType put16(MpuAddressRegionType *region, CoreIdType core_id, AthrillAddrType address, uint16 data)
{
	(void)core_id;
	return put(region, address, sizeof(data), data);
}

static Std_ReturnType put32(MpuAddressRegionType *region, CoreIdType core_id, AthrillAddrType address, uint32 data)
{
	(void)core_id;
	return put(region, address, sizeof(data), data);
}

static Std_ReturnType get_pointer(MpuAddressRegionType *region, CoreIdType core_id, AthrillAddrType address, uint8 **data)
{
	(void)region;
	(void)core_id;
	(void)address;
	(void)data;
	return STD_E_SEGV;
}

/* Nobody changes it; the memory map has no const pointer. */
static MpuAddressRegionOperationType window_ops = {
	.get_data8 = get8,
	.get_data16 = get16,
	.get_data32 = get32,
	.put_data8 = put8,
	.put_data16 = put16,
	.put_data32 = put32,
	.get_pointer = get_pointer,
};

sint32 xtensa_host_mmio_register(void *context, uint64 address, uint64 size,
	const AthrillDeviceMmioOps *ops, void *instance, AthrillDeviceMmioToken *token)
{
	XtensaDeviceState *device = context;
	uint32 number = mpu_address_map.dynamic_map_num;
	MpuAddressRegionType *regions;
	RegisterWindow *window = NULL;
	uint32 i;

	if ((size == 0U) || (address > UINT32_MAX) || (size > (0x100000000ULL - address))) {
		return -1;
	}
	for (i = 0U; (i < MAX_REGISTER_WINDOWS) && (window == NULL); i++) {
		if (!device->windows[i].active) {
			window = &device->windows[i];
			token->value = i;
		}
	}
	if (window == NULL) {
		return -1;
	}
	regions = realloc(mpu_address_map.dynamic_map, (number + 1U) * sizeof(*regions));
	if (regions == NULL) {
		return -1;
	}
	mpu_address_map.dynamic_map = regions;
	mpu_address_map.dynamic_map_num = number + 1U;
	*window = (RegisterWindow){ .ops = ops, .instance = instance, .region = number, .active = TRUE };
	regions[number] = (MpuAddressRegionType){
		.type = DEVICE,
		.is_malloc = FALSE,
		.permission = MPU_ADDRESS_REGION_PERM_ALL,
		.start = (AthrillAddrType)address,
		.size = (AthrillAddrType)size,
		.mask = MPU_ADDRESS_REGION_MASK_ALL,
		.data = (uint8 *)window,
		.ops = &window_ops,
	};
	return 0;
}

static void mmio_unregister(void *context, AthrillDeviceMmioToken token)
{
	XtensaDeviceState *device = context;
	RegisterWindow *window;

	if (token.value >= MAX_REGISTER_WINDOWS) {
		return;
	}
	window = &device->windows[token.value];
	if (window->active && (window->region < mpu_address_map.dynamic_map_num)) {
		mpu_address_map.dynamic_map[window->region].size = 0U;
	}
	window->active = FALSE;
}

/* The one cell of an interrupt is its source. */
static sint32 irq_resolve(void *context, const AthrillDeviceSpecifier *specifier, AthrillDeviceIrqLine *line)
{
	(void)context;
	if ((specifier->cell_count != 1U) || (specifier->provider_compatible == NULL)
		|| (strcmp(specifier->provider_compatible, "espressif,esp32s3-intmtx") != 0)
		|| (specifier->cells[0] >= ATHRILL_ESP32S3_INTMTX_SOURCES)) {
		return -1;
	}
	line->value = specifier->cells[0];
	return 0;
}

static sint32 irq_set(void *context, AthrillDeviceIrqLine line, std_bool asserted)
{
	esp32s3_set_source(context, (uint32)line.value, asserted);
	return 0;
}

static std_bool irq_is_active(void *context, AthrillDeviceIrqLine line)
{
	return esp32s3_source(context, (uint32)line.value);
}

static uint64 time_now(void *context)
{
	(void)context;
	return cpuemu_get_clock();
}

static uint64 time_frequency_hz(void *context)
{
	(void)context;
	return (uint64)virtual_cpu.cpu_freq * 1000000U;
}

static sint32 clock_frequency_hz(void *context, AthrillDeviceNodeId node, const char *clock_name, uint64 *frequency)
{
	(void)node;
	(void)clock_name;
	*frequency = time_frequency_hz(context);
	return 0;
}

static sint32 memory_read(void *context, uint64 address, void *data, uint32 size)
{
	uint8 *bytes = data;
	uint32 i;

	(void)context;
	for (i = 0U; i < size; i++) {
		if (bus_get_data8(0U, (AthrillAddrType)(address + i), &bytes[i]) != STD_E_OK) {
			return -1;
		}
	}
	return 0;
}

static sint32 memory_write(void *context, uint64 address, const void *data, uint32 size)
{
	const uint8 *bytes = data;
	uint32 i;

	(void)context;
	if ((address <= UINT32_MAX) && esp32s3_device_write((uint32)address, data, size)) {
		return 0;
	}
	for (i = 0U; i < size; i++) {
		if (bus_put_data8(0U, (AthrillAddrType)(address + i), bytes[i]) != STD_E_OK) {
			return -1;
		}
#ifdef ATHRILL_ENABLE_JIT
		/* A transfer crossing regions can reach RAM one byte at a time. */
		XtensaDeviceState *device = context;
		uint8 *memory;

		if (device->jit != NULL && mpu_get_host_memory(0U, (AthrillAddrType)(address + i), 1U, TRUE, &memory) == STD_E_OK) {
			xtensa_jit_written(device, memory, 1U);
		}
#endif
	}
	return 0;
}

Std_ReturnType xtensa_host_config_string(const XtensaDeviceState *device, const char *key, char **value)
{
	return athrill_machine_get_devcfg_string(device->machine, key, value, FALSE);
}

static sint32 numeric_value(XtensaDeviceState *device, const char *key, const char **value)
{
	NumericHostValue *entry;
	uint32 number;
	uint32 i;

	for (i = 0U; i < device->numeric_value_count; i++) {
		if (strcmp(device->numeric_values[i].key, key) == 0) {
			*value = device->numeric_values[i].value;
			return 0;
		}
	}
	if (((cpuemu_get_devcfg_value(key, &number) != STD_E_OK) && (cpuemu_get_devcfg_value_hex(key, &number) != STD_E_OK))
		|| (i == MAX_HOST_VALUES) || (strlen(key) >= sizeof(entry->key))) {
		return -1;
	}
	entry = &device->numeric_values[i];
	(void)snprintf(entry->key, sizeof(entry->key), "%s", key);
	(void)snprintf(entry->value, sizeof(entry->value), "%u", number);
	device->numeric_value_count++;
	*value = entry->value;
	return 0;
}

static sint32 host_value(void *context, const char *key, const char **value)
{
	XtensaDeviceState *device = context;
	char *text;

	if ((key == NULL) || (value == NULL)) {
		return -1;
	}
#ifdef ATHRILL_TARGET_SUPPORTS_MULTI_INSTANCE
	if (strcmp(key, ATHRILL_DEVICE_MACHINE_INDEX_HOST_VALUE) == 0) {
		*value = device->machine_index;
		return 0;
	}
	if (strcmp(key, ATHRILL_DEVICE_INDEPENDENT_HOST_VALUE) == 0) {
		*value = xtensa_is_process() ? "0" : "1";
		return 0;
	}
#endif
	if (xtensa_host_config_string(device, key, &text) == STD_E_OK) {
		*value = text;
		return 0;
	}
	return numeric_value(device, key, value);
}

static sint32 console_write(void *context, uint32 channel, uint8 data)
{
	(void)context;
	return ((channel <= UINT8_MAX) && dbg_serial_putchar((uint8)channel, data)) ? 0 : -1;
}

static void request_system_reset(void *context, uint32 reason)
{
	XtensaDeviceState *device = context;

	(void)reason;
	device->reset_system = TRUE;
	device->tick_now = TRUE;
}

static void request_cpu_reset(void *context, uint32 reason)
{
	XtensaDeviceState *device = context;

	(void)reason;
	device->reset_core[0] = TRUE;
	device->tick_now = TRUE;
}

static void request_core_reset(void *context, uint32 core, uint32 reason)
{
	XtensaDeviceState *device = context;

	(void)reason;
	if (core < ATHRILL_ESP32S3_CORES) {
		device->reset_core[core] = TRUE;
		device->tick_now = TRUE;
	}
}

static void set_core_stall(void *context, uint32 core, std_bool stall)
{
	if (core < ATHRILL_ESP32S3_CORES) {
		esp32s3_stall(context, core, stall);
	}
}

static void set_cpu_clock(void *context, uint64 hz)
{
	XtensaDeviceState *device = context;

	xtensa_cpu_clock_set(&device->cpu_clock, cpuemu_get_clock(), hz, time_frequency_hz(context));
}

static void end_batch(void *context)
{
	XtensaDeviceState *device = context;

	device->tick_now = TRUE;
}

#ifdef ATHRILL_ENABLE_POLL_FAST_FORWARD
/* The model makes this promise within its read. A real tick still comes first. */
static void stable_read(void *context)
{
	XtensaDeviceState *device = context;

	device->live_read = FALSE;
	device->poll_stop = virtual_cpu.poll_fast_forward.enabled && !device->tick_now;
}
#endif

#ifdef ATHRILL_TARGET_SUPPORTS_MULTI_INSTANCE
static std_bool console_read(void *context, uint32 channel, uint64 since, uint8 *data)
{
	(void)context;
	return (channel == 0U) && cpuemu_console_input_read(since, data);
}

static std_bool restoring(void *context)
{
	(void)context;
	return athrill_machine_restoring();
}

static const char *changes_directory(void *context)
{
	(void)context;
	return athrill_machine_changes_directory();
}
#endif

const AthrillDeviceTargetOps xtensa_host_ops = {
	.abi_major = ATHRILL_DEVICE_ABI_MAJOR,
	.abi_minor = ATHRILL_DEVICE_ABI_MINOR,
	.struct_size = sizeof(AthrillDeviceTargetOps),
	.mmio_register = xtensa_host_mmio_register,
	.mmio_unregister = mmio_unregister,
	.irq_resolve = irq_resolve,
	.irq_set = irq_set,
	.irq_is_active = irq_is_active,
	.time_now = time_now,
	.time_frequency_hz = time_frequency_hz,
	.clock_frequency_hz = clock_frequency_hz,
	.memory_read = memory_read,
	.memory_write = memory_write,
	.host_value = host_value,
	.console_write = console_write,
	.end_batch = end_batch,
#ifdef ATHRILL_ENABLE_POLL_FAST_FORWARD
	.stable_read = stable_read,
#endif
	.request_system_reset = request_system_reset,
	.request_cpu_reset = request_cpu_reset,
	.set_cpu_clock = set_cpu_clock,
	.request_core_reset = request_core_reset,
	.set_core_stall = set_core_stall,
#ifdef ATHRILL_TARGET_SUPPORTS_MULTI_INSTANCE
	.console_read = console_read,
	.restoring = restoring,
	.changes_directory = changes_directory,
#endif
};
