/*
 * The windowed calls of a host, with two stacks and one core. The task
 * runs until its next delay. None of the Bluetooth functions may run here.
 */
#include <stdint.h>

#define REG(address) (*(volatile uint32_t *)(address))
#define VHCI(offset) REG(0x600f0000U + (offset))
#define INVALID_STATE 0x103
#define INVALID_ARGUMENT 0x102
#define NO_MEMORY 0x101

void print(const char *text)
{
	while (*text) {
		while (((REG(0x6000001cU) >> 16) & 0x3ffU) > 100U) {
		}
		REG(0x60000000U) = (uint8_t)*text++;
	}
}

static void fail(const char *text)
{
	print(text);
	for (;;) {
	}
}

#define check(condition) do { if (!(condition)) fail("S3 failed: " #condition "\n"); } while (0)

struct callbacks {
	void (*available)(void);
	int (*receive)(uint8_t *, uint16_t);
};

#define STUB(type, name, args) \
	__attribute__((noipa)) type name args { fail("S3 not redirected: " #name "\n"); __builtin_unreachable(); }

STUB(int, esp_bt_controller_init, (const void *cfg))
STUB(int, esp_bt_controller_enable, (int mode))
STUB(int, esp_bt_controller_disable, (void))
STUB(int, esp_bt_controller_deinit, (void))
STUB(int, esp_bt_controller_get_status, (void))
STUB(int, esp_vhci_host_check_send_available, (void))
STUB(void, esp_vhci_host_send_packet, (const uint8_t *data, uint16_t length))
STUB(int, esp_vhci_host_register_callback, (const struct callbacks *cb))
STUB(int, esp_ble_tx_power_set, (int type, int power))
STUB(int, esp_ble_tx_power_set_enhanced, (int type, int handle, int power))

uint8_t task_stack[4096] __attribute__((aligned(16)));
void (*task)(void *);
uint32_t other;
static int refuse;

int xTaskCreatePinnedToCore(void (*entry)(void *), const char *name, uint32_t bytes, void *argument,
                            uint32_t priority, void **handle, uint32_t core)
{
	const char *expected = "btAthrill";

	check(!task && !other && bytes == sizeof(task_stack) && !argument && priority == 23 && core == 0);
	check((uintptr_t)handle == 0x600f0020U);
	while (*expected) {
		check(*name++ == *expected++);
	}
	check(!*name);
	if (refuse) {
		return 0;
	}
	task = entry;
	*handle = task_stack;
	return 1;
}

void vTaskDelete(void *handle)
{
	check(task && handle == task_stack);
	task = 0;
	other = 0;
}

void vTaskDelay(uint32_t ticks);

#if defined(ADVERTISE) || defined(SCAN)
static int receive(uint8_t *data, uint16_t length)
{
	if (data[1] == 14) {
		check(length == 7 && data[6] == 0);
		return 0;
	}
	/* One LE Advertising Report, with the peer's random address and name. */
	static const uint8_t report[] = {4, 0x3e, 16, 2, 1, 0, 1, 2, 0, 0, 0, 0, 0xc0, 4, 3, 9, 'S', '3'};

	check(length == sizeof(report) + 1);
	for (unsigned i = 0; i < sizeof(report); i++) {
		check(data[i] == report[i]);
	}
	print("S3 heard S3 at C0:00:00:00:00:02\n");
	return 0;
}

static void start_radio(void)
{
	static const struct callbacks callbacks = {0, receive};

	REG(0x60000078U) = 0x03500000U;	/* 80 MHz / 87, as in board/board.c */
	REG(0x60000014U) = 87U;
	check(esp_bt_controller_init(&callbacks) == 0);
	check(esp_bt_controller_enable(1) == 0);
	check(esp_vhci_host_register_callback(&callbacks) == 0);
#ifdef ADVERTISE
	static const uint8_t address[] = {1, 5, 32, 6, 2, 0, 0, 0, 0, 0xc0};
	static const uint8_t parameters[] = {1, 6, 32, 15, 32, 0, 32, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 7, 0};
	static const uint8_t name[36] = {1, 8, 32, 32, 4, 3, 9, 'S', '3'};
	static const uint8_t enable[] = {1, 10, 32, 1, 1};

	esp_vhci_host_send_packet(address, sizeof(address));
	esp_vhci_host_send_packet(parameters, sizeof(parameters));
	esp_vhci_host_send_packet(name, sizeof(name));
	esp_vhci_host_send_packet(enable, sizeof(enable));
	print("S3 advertising\n");
#else
	/* Set Event Mask, bit 61 for LE Meta Event. */
	static const uint8_t mask[] = {1, 1, 12, 8, 0, 0, 0, 0, 0, 0, 0, 0x20};
	static const uint8_t enable[] = {1, 12, 32, 2, 1, 1};

	esp_vhci_host_send_packet(mask, sizeof(mask));
	esp_vhci_host_send_packet(enable, sizeof(enable));
	print("S3 scanning\n");
#endif
	for (;;) {
		vTaskDelay(1);
	}
}
#elif defined(RESTART)
static void restart(void)
{
	static const struct callbacks callbacks = {0, 0};
	uint32_t run = REG(0x60008050U);	/* RTC_STORE0 survives a core reset */

	task = 0;
	other = 0;
	check(esp_bt_controller_get_status() == 0);
	check(!VHCI(24) && !VHCI(28) && !VHCI(32) && !VHCI(36));
	check(esp_bt_controller_init(&callbacks) == 0);
	check(esp_bt_controller_enable(1) == 0);
	check(esp_bt_controller_get_status() == 2 && VHCI(32));
	VHCI(24) = VHCI(28) = VHCI(36) = 1;
	print("S3 enabled\n");
	if (run < 2) {
		while ((REG(0x6000001cU) >> 16) & 0x3ffU) {
		}
		REG(0x60008050U) = run + 1;
		REG(0x60008000U) |= 1U << 5;	/* RTC_OPTIONS0, core 0 only */
		fail("S3 reset failed\n");
	}
}
#else
static const uint8_t reset[] = {1, 3, 12, 0};
static const uint8_t address[] = {1, 9, 16, 0};
static const uint8_t random_bytes[] = {1, 24, 32, 0};
static const uint8_t advertise[] = {1, 10, 32, 1, 1};
static const uint8_t replies[][15] = {
	{4, 14, 4, 1, 3, 12, 0},
	{4, 14, 10, 1, 9, 16, 0, 1, 0, 0, 0, 0, 2},
	{4, 14, 12, 1, 24, 32, 0, 0x97, 0x87, 0x6d, 0x58, 0xd8, 0x68, 0x7d, 0xfb},
	{4, 14, 4, 1, 10, 32, 0},
};
static unsigned sent, received;

static void available(void)
{
	check(esp_vhci_host_check_send_available());
	sent++;
}

static int receive(uint8_t *data, uint16_t length)
{
	const uint8_t *reply = replies[received];
	unsigned i;

	check(received < 4 && length == 3U + reply[2] && ((uintptr_t)data & 3U) == 0U);
	check(data >= task_stack && data + length <= task_stack + sizeof(task_stack));
	for (i = 0; i < length; i++) {
		check(data[i] == reply[i]);
	}
	received++;
	if (received == 1) {
		esp_vhci_host_send_packet(address, sizeof(address));
	}
	return 0;
}

static const struct callbacks callbacks = {available, receive};
static const struct callbacks none = {0, 0};

static void cycle(void)
{
	check(esp_bt_controller_get_status() == 0);
	check(esp_bt_controller_enable(1) == INVALID_STATE);
	check(esp_bt_controller_disable() == INVALID_STATE);
	check(esp_bt_controller_deinit() == INVALID_STATE);
	check(esp_bt_controller_init(0) == INVALID_ARGUMENT);
	check(esp_vhci_host_register_callback(&callbacks) == -1);
	check(!esp_vhci_host_check_send_available());
	refuse = 1;
	check(esp_bt_controller_init(&callbacks) == NO_MEMORY);
	check(esp_bt_controller_get_status() == 0);
	refuse = 0;
	check(esp_bt_controller_init(&callbacks) == 0);
	check(esp_bt_controller_get_status() == 1);
	check(esp_bt_controller_init(0) == INVALID_STATE);
	check(esp_bt_controller_disable() == INVALID_STATE);
	check(esp_bt_controller_enable(2) == INVALID_ARGUMENT);
	check(esp_vhci_host_register_callback(&callbacks) == -1);
	esp_vhci_host_send_packet(reset, sizeof(reset));
	check(!esp_vhci_host_check_send_available());
	check(esp_bt_controller_enable(1) == 0);
	check(esp_bt_controller_get_status() == 2);
	check(esp_bt_controller_enable(1) == INVALID_STATE);
	check(esp_bt_controller_deinit() == INVALID_STATE);
	check(esp_bt_controller_init(&callbacks) == INVALID_STATE);
	check(esp_ble_tx_power_set(0, 0) == 0 && esp_ble_tx_power_set_enhanced(0, 0, 0) == 0);
	check(esp_vhci_host_check_send_available());
	print("S3 enabled\n");

	sent = received = 0;
	check(esp_vhci_host_register_callback(&none) == 0);
	esp_vhci_host_send_packet(reset, sizeof(reset));
	vTaskDelay(1);
	check(!VHCI(12) && !VHCI(20));
	check(esp_vhci_host_register_callback(&callbacks) == 0);
	esp_vhci_host_send_packet(reset, sizeof(reset));
	vTaskDelay(1);
	check(sent == 1 && received == 2);
	vTaskDelay(1);
	check(sent == 2 && received == 2);
	print("S3 HCI_Reset and Read_BD_ADDR\n");
	esp_vhci_host_send_packet(random_bytes, sizeof(random_bytes));
	vTaskDelay(1);
	check(sent == 3 && received == 3);
	print("S3 LE Rand\n");
	esp_vhci_host_send_packet(advertise, sizeof(advertise));
	vTaskDelay(1);
	check(sent == 4 && received == 4);
	print("S3 advertising\n");

	check(esp_bt_controller_disable() == 0);
	check(esp_bt_controller_get_status() == 1 && !VHCI(24) && !VHCI(28));
	check(esp_bt_controller_deinit() == 0);
	check(!task && !other && !VHCI(32));
	check(esp_bt_controller_get_status() == 0);
	print("S3 idle\n");
}
#endif

int main(void)
{
	REG(0x6001f048U) = 0;
#if defined(ADVERTISE) || defined(SCAN)
	start_radio();
#elif defined(RESTART)
	restart();
#else
	cycle();
	cycle();
#endif
	print("S3 end\n");
	for (;;) {
	}
}
