#include "device_tree.h"
#include "cpu.h"
#include "cpu_config.h"
#include "cpuemu_ops.h"
#include "esp32s3.h"
#include "mpu.h"
#include "target_host.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_DTB_SIZE (16U * 1024U * 1024U)

/* The nodes of the Devicetree that are here, and not models of athrill-device */
static const char *const own_parts[] = { "cdns,tensilica-xtensa-lx7", "espressif,esp32s3-intmtx" };

void xtensa_device_fail(XtensaDeviceState *device)
{
	if (xtensa_is_process()) {
		exit(1);
	}
	device->failed = TRUE;
}

/* In the configuration, a comma of a path is %2C. */
static void replace_commas(char *text)
{
	char *code;

	while (((code = strstr(text, "%2C")) != NULL) || ((code = strstr(text, "%2c")) != NULL)) {
		*code = ',';
		memmove(code + 1, code + 3, strlen(code + 3) + 1U);
	}
}

/* DEVICE_CONFIG_DEVICE_PLUGIN_0 and on: compatible=path. Returns how many, or -1. */
static int find_plugins(XtensaDeviceState *device, AthrillDevicePluginPath *plugins)
{
	uint32 i;

	for (i = 0U; i < MAX_PLUGINS; i++) {
		char *mapping = device->plugin_mappings[i];
		char key[64];
		char *value;
		char *path;

		(void)snprintf(key, sizeof(key), "DEVICE_CONFIG_DEVICE_PLUGIN_%u", i);
		if (xtensa_host_config_string(device, key, &value) != STD_E_OK) {
			break;
		}
		path = strchr(value, '=');
		if ((path == NULL) || (path == value) || (path[1] == '\0') || (strlen(value) >= MAX_PLUGIN_MAPPING)) {
			printf("ERROR: %s must be compatible=path\n", key);
			return -1;
		}
		strcpy(mapping, value);
		path = &mapping[path - value];
		*path++ = '\0';
		replace_commas(mapping);
		replace_commas(path);
		plugins[i].compatible = mapping;
		plugins[i].library_path = path;
	}
	return (int)i;
}

void xtensa_board_destroy(void)
{
	XtensaDeviceState *device = &virtual_cpu.target_state.device;

	if (device->runtime != NULL) {
		athrill_device_destroy(device->runtime);
		device->runtime = NULL;
	}
}

void xtensa_board_build(XtensaDeviceState *device)
{
	AthrillDevicePluginPath plugins[MAX_PLUGINS];
	AthrillDeviceBuildOptions options = {
		.plugins = plugins,
		.target_compatibles = own_parts,
		.target_compatible_count = sizeof(own_parts) / sizeof(own_parts[0]),
		.maximum_dtb_size = MAX_DTB_SIZE,
	};
	AthrillDeviceHostValue tick_skip = { .key = ATHRILL_DEVICE_TICK_SKIP_HOST_VALUE };
#ifdef ATHRILL_ENABLE_MULTI_INSTANCE
	AthrillMachineDeviceBus bus;
#endif
	char *path;
	int plugin_count;

	if (xtensa_host_config_string(device, "DEVICE_CONFIG_DEVICE_TREE", &path) != STD_E_OK) {
		return;
	}
	plugin_count = find_plugins(device, plugins);
	if (plugin_count < 0) {
		xtensa_device_fail(device);
		return;
	}
	options.dtb_path = path;
	if (xtensa_host_ops.host_value(device, tick_skip.key, &tick_skip.value) == 0) {
		options.host_values = &tick_skip;
		options.host_value_count = 1U;
	}
	options.plugin_count = (uint32)plugin_count;
	device->has_plugins = plugin_count != 0;
#ifdef ATHRILL_ENABLE_MULTI_INSTANCE
	bus = athrill_machine_device_bus(athrill_current_thread_machine());
	options.bus.ops = bus.ops;
	options.bus.bus = bus.bus;
	options.bus.machine = bus.machine;
	device->has_bus = bus.ops != NULL;
#endif
	if (athrill_device_build(&options, &xtensa_host_ops, device, &device->runtime) != 0) {
		printf("ERROR: the board of DEVICE_CONFIG_DEVICE_TREE cannot be made\n");
		xtensa_device_fail(device);
		return;
	}
	if (!esp32s3_init(device)) {
		printf("ERROR: no room in the memory map for the interrupt matrix\n");
		xtensa_device_fail(device);
		return;
	}
	mpu_address_map.map[MPU_ADDRESS_REGION_INX_SERIAL].size = 0U;	/* the board has its own UART */
	esp32s3_reset(device);
	device->tick_now = TRUE;
	if (xtensa_is_process() && !device->destroy_registered) {
		device->destroy_registered = TRUE;
		(void)atexit(xtensa_board_destroy);
	}
}

void xtensa_board_tick(XtensaDeviceState *device, uint64 clock)
{
	AthrillDeviceTickResult result;

	device->tick_now = FALSE;
	if (athrill_device_tick(device->runtime, clock, &result) != 0) {
		printf("ERROR: a device cannot go on\n");
		xtensa_device_fail(device);
		return;
	}
	device->can_skip = result.can_skip;
	device->next_tick = (result.next_event_interval > (UINT64_MAX - clock)) ? UINT64_MAX
		: (clock + result.next_event_interval);
}

std_bool xtensa_board_console_input(uint8 data)
{
	XtensaDeviceState *device = &virtual_cpu.target_state.device;

	device->tick_now = TRUE;
	return (device->runtime != NULL) && (athrill_device_console_input(device->runtime, 0U, data) == 0);
}
