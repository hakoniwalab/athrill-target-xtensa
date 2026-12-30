/*
 * The ROM loads this program from the flash. It shows a part of the flash in
 * the window of each bus and calls functions there. Then it resets the chip,
 * and after that core 0, and is loaded again each time.
 *
 * The same program also runs in the place of the ROM: test/build.sh.
 */
#include <stdint.h>

#define REGISTER(address) (*(volatile uint32_t *)(address))
#define UART0_FIFO REGISTER(0x60000000U)
#define UART0_STATUS REGISTER(0x6000001cU)
#define UART0_WAITING ((UART0_STATUS >> 16) & 0x3ffU)
#define RTC(offset) REGISTER(0x60008000U + (offset))
#define RTC_OPTIONS0 RTC(0x00U)
#define SYSTEM_RESET (1U << 31)
#define CORE_0_RESET (1U << 5)
#define RTC_RESET_STATE RTC(0x38U)
#define RTC_STORE0 RTC(0x50U)
#define RTC_WDTCONFIG0 RTC(0x98U)
#define RTC_WDTWPROTECT RTC(0xb0U)
#define TIMG0_WDTCONFIG0 REGISTER(0x6001f048U)
#define TIMG0_WDTWPROTECT REGISTER(0x6001f064U)
#define WATCHDOG_KEY 0x50d83aa1U
#define DCACHE_CTRL REGISTER(0x600c4000U)
#define DCACHE_CTRL1 REGISTER(0x600c4004U)
#define ICACHE_CTRL REGISTER(0x600c4060U)
#define ICACHE_CTRL1 REGISTER(0x600c4064U)
#define PAGES ((volatile uint32_t *)0x600c5000U)

#define IN_FLASH(name) __attribute__((section(name)))
#define NUMBERS 256U
#define PAGE_SIZE 0x10000U

static const uint32_t numbers[NUMBERS] IN_FLASH(".flash.rodata") = { [0] = 17U, [127] = 4U, [128] = 9U, [255] = 25U };

void print(const char *text)
{
	for (; *text != '\0'; text++) {
		while (UART0_WAITING > 100U) {
		}
		UART0_FIFO = (uint8_t)*text;
	}
}

static void print_number(const char *text, uint32_t value)
{
	char digits[] = "00000000\n";
	uint32_t i;

	for (i = 8U; i > 0U; i--) {
		digits[i - 1U] = "0123456789abcdef"[value & 15U];
		value >>= 4;
	}
	print(text);
	print(digits);
}

IN_FLASH(".flash.text") __attribute__((noinline))
static uint32_t sum(const volatile uint32_t *from, uint32_t count)
{
	uint32_t result = 0U;
	uint32_t i;

	for (i = 0U; i < count; i++) {
		result = (result * 31U) + from[i];
	}
	return result;
}

/* At the same place of two pages */
IN_FLASH(".flash.one") __attribute__((noinline))
uint32_t one(void)
{
	return 1U;
}

IN_FLASH(".flash.two") __attribute__((noinline))
uint32_t two(void)
{
	return 2U;
}

static void show_page(uint32_t entry, uint32_t page)
{
	PAGES[entry] = page;
	__asm__ volatile("memw\n\tisync");
}

static void use_flash(void)
{
	uint32_t (*const either)(void) = (uint32_t (*)(void))((uintptr_t)one + (2U * PAGE_SIZE));

	DCACHE_CTRL |= 1U;
	ICACHE_CTRL |= 1U;
	DCACHE_CTRL1 = 0U;
	ICACHE_CTRL1 = 0U;
	show_page(0U, 0U);
	show_page(1U, 1U);
	print_number("S3 both pages ", sum(numbers, NUMBERS));
	show_page(511U, 1U);
	print_number("S3 the end of the window ", sum((const uint32_t *)0x3dff0000U, NUMBERS / 2U));
	/* A real chip has a cache, and would have to be told of the second page. */
	show_page(2U, 0U);
	print_number("S3 a function of page 0 ", either());
	show_page(2U, 1U);
	print_number("S3 the one of page 1 ", either());
}

/* The rights of the region of 512 MiB from 0x20000000 on, where nothing is */
static void use_rights(void)
{
	uint32_t address = 0x20000000U;
	uint32_t code = 3U;
	uint32_t data = 5U;

	__asm__ volatile("witlb %0, %2\n\tisync\n\twdtlb %1, %2\n\tdsync" : : "r"(code), "r"(data), "r"(address));
	__asm__ volatile("ritlb1 %0, %2\n\trdtlb1 %1, %2" : "=r"(code), "=r"(data) : "r"(address));
	print_number("S3 rights to fetch ", code);
	print_number("S3 rights to load and store ", data);
}

/* The program runs longer than the watchdogs of the ROM wait. */
static void stop_watchdogs(void)
{
	RTC_WDTWPROTECT = WATCHDOG_KEY;
	RTC_WDTCONFIG0 = 0U;
	TIMG0_WDTWPROTECT = WATCHDOG_KEY;
	TIMG0_WDTCONFIG0 = 0U;
}

/* Until the last character is out: at 115200 baud it takes 87 microseconds, and longer without the settings of the ROM. */
static void wait_for_uart(void)
{
	uint32_t start;
	uint32_t now;

	while (UART0_WAITING != 0U) {
	}
	__asm__ volatile("rsr.ccount %0" : "=r"(start));
	do {
		__asm__ volatile("rsr.ccount %0" : "=r"(now));
	} while ((now - start) < 120000U);
}

void main(void)
{
	uint32_t run = RTC_STORE0;

	stop_watchdogs();
	print_number("S3 reset cause ", RTC_RESET_STATE & 0x3fU);
	RTC_STORE0 = run + 1U;
	if (run == 0U) {
		use_flash();
		use_rights();
		wait_for_uart();
		RTC_OPTIONS0 |= SYSTEM_RESET;
	} else if (run == 1U) {
		wait_for_uart();
		RTC_OPTIONS0 |= CORE_0_RESET;
	}
	print("S3 end\n");
	for (;;) {
	}
}
