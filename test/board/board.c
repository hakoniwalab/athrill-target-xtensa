/*
 * Both cores of the ESP32-S3 with its UART, system timer, timer group and
 * interrupt matrix. Core 0 starts core 1. Each core has its own interrupts and
 * prints its own lines, with interrupts of the UART. What is printed does not
 * depend on how fast the program runs.
 *
 * With STOP_CORE1 core 0 also stalls core 1 and resets it, which esp-emu does
 * not have.
 */
#include "board.h"

uint32_t core1_stack[2048] __attribute__((aligned(16)));

#define SYSTIMER(offset) REGISTER(0x60023000U + (offset))
#define TIMG0(offset) REGISTER(0x6001f000U + (offset))
#define TIMG1(offset) REGISTER(0x60020000U + (offset))
#define CONTROL REGISTER(0x600c0000U)
#define CONTROL_STALL 1U
#define CONTROL_CLOCK 2U
#define CONTROL_RESET 4U
#define MESSAGE REGISTER(0x600c0004U)
/* The RTC controller: SW_STALL_APPCPU_C0 and SW_APPCPU_RST, the causes of the last resets, SW_STALL_APPCPU_C1 */
#define RTC_OPTIONS REGISTER(0x60008000U)
#define RTC_STALL_C0 2U
#define RTC_RESET_CORE1 0x10U
#define RTC_CAUSES REGISTER(0x60008038U)
#define RTC_STALL REGISTER(0x600080bcU)
#define RTC_STALL_C1 0x02100000U
#define FROM_CPU_ADDRESS(n) (0x600c0030U + (4U * (n)))
#define FROM_CPU(n) REGISTER(FROM_CPU_ADDRESS(n))
#define SOURCE_TIMG0 50U
#define SOURCE_SYSTIMER 57U
#define SOURCE_FROM_CPU 79U

/* Interrupts of levels 1, 2 and 3 that follow their line */
#define ALARM_INTERRUPT 19U
#define TIMER_INTERRUPT 2U
#define CALL_INTERRUPT 23U
#define BOTH_INTERRUPT 9U
#define KNOCK_INTERRUPT 12U

#define ALARMS 20U
#define CALLS 200U

static volatile uint32_t starts;
static volatile uint32_t first_ccount;
static volatile uint32_t first_interrupts;
static volatile uint32_t alive;
static volatile uint32_t wakes;
static volatile uint32_t longest_step;
static volatile uint32_t step;		/* what core 1 may do */
static volatile uint32_t done;		/* what it has done */

static uint32_t ccount(void)
{
	uint32_t value;

	READ_SPECIAL(ccount, value);
	return value;
}

static void wait_clocks(uint32_t clocks)
{
	uint32_t start = ccount();

	while ((ccount() - start) < clocks) {
	}
}

/* A comparator of the system timer for each core, 16 MHz / 160 */
static void alarms(uint32_t core)
{
	take(core, SOURCE_SYSTIMER + core, ALARM_INTERRUPT + core, 0x6002306cU, 1U << core, ALARMS);
	SYSTIMER(0x34U + (4U * core)) = 0x40000000U + 160U;
	SYSTIMER(0x50U + (4U * core)) = 1U;
	SYSTIMER(0x00U) |= 1U << (24U - core);
	SYSTIMER(0x64U) |= 1U << core;
	wait_for(core, ALARM_INTERRUPT + core, ALARMS);
	print_line(core, "alarms of the system timer:", cores[core].lines[ALARM_INTERRUPT + core].count);
}

/* A timer of group 0 for each core, 80 MHz / 80, once after 50 us */
static void timer(uint32_t core)
{
	uint32_t base = 0x24U * core;

	take(core, SOURCE_TIMG0 + core, TIMER_INTERRUPT + core, 0x6001f07cU, 1U << core, 1U);
	TIMG0(base + 0x18U) = 1000U;	/* it starts at 1000 */
	TIMG0(base + 0x1cU) = 0U;
	TIMG0(base + 0x20U) = 1U;
	TIMG0(base + 0x10U) = 1050U;
	TIMG0(base + 0x14U) = 0U;
	TIMG0(0x70U) |= 1U << core;
	TIMG0(base) = 0xc0000400U + (80U << 13);
	wait_for(core, TIMER_INTERRUPT + core, 1U);
	print_line(core, "alarms of its timer:", cores[core].lines[TIMER_INTERRUPT + core].count);
}

/* Each core answers the other one. */
static void calls(uint32_t core)
{
	uint32_t i;

	take(core, SOURCE_FROM_CPU + core, CALL_INTERRUPT, FROM_CPU_ADDRESS(core), 0U, CALLS);
	take(core, SOURCE_FROM_CPU + 2U, BOTH_INTERRUPT, 0U, 0U, 1U);
	if (core == 1U) {
		done = 1U;
	}
	else {
		while (done != 1U) {
		}
		FROM_CPU(2U) = 1U;		/* both cores take this one */
		FROM_CPU(1U) = 1U;
	}
	for (i = 1U; i <= CALLS; i++) {
		wait_for(core, CALL_INTERRUPT, i);
		if ((core == 1U) || (i < CALLS)) {
			FROM_CPU(1U - core) = 1U;
		}
	}
}

static void print_calls(uint32_t core)
{
	print_line(core, "calls of the other core:", cores[core].lines[CALL_INTERRUPT].count);
	print_line(core, "interrupts of a source of both cores:", cores[core].lines[BOTH_INTERRUPT].count);
}

static void core1_main(void)
{
	uint32_t before = ccount();

	first_ccount = before;
	READ_SPECIAL(interrupt, first_interrupts);
	clear(1U);
	take(1U, SOURCE_FROM_CPU + 3U, KNOCK_INTERRUPT, FROM_CPU_ADDRESS(3U), 0U, 1000U);
	starts++;
	while (step < 1U) {
		uint32_t now = ccount();

		if ((now - before) > longest_step) {
			longest_step = now - before;
		}
		before = now;
		alive++;
	}
	while (step < 2U) {
	}
	alarms(1U);
	timer(1U);
	done = 2U;
	while (step < 3U) {
	}
	calls(1U);
	while (step < 4U) {
	}
	print_calls(1U);
	done = 4U;
	for (;;) {
		wakes++;
		__asm__ volatile("waiti 15");
	}
}

static uint32_t is_alive(void)
{
	uint32_t before = alive;

	wait_clocks(20000U);
	return (alive != before) ? 1U : 0U;
}

static void start_core1(void)
{
	uint32_t i;
	uint32_t used = 0U;

	print_line(0U, "core 1 runs after a reset of the chip:", is_alive());
	for (i = 0U; i < (sizeof(core1_stack) / sizeof(core1_stack[0])); i++) {
		used |= core1_stack[i];
	}
	print_line(0U, "it has used its stack:", (used != 0U) ? 1U : 0U);
	MESSAGE = (uint32_t)core1_main;
	CONTROL = CONTROL_CLOCK;
	BARRIER();
	print_line(0U, "core 1 runs with its clock on and no reset:", is_alive());
	print_line(0U, "it has started:", starts);
	print_line(0U, "its CCOUNT began near 0:", (first_ccount < 2000U) ? 1U : 0U);
}

#ifdef STOP_CORE1
static uint32_t knocks(void)
{
	return cores[1].lines[KNOCK_INTERRUPT].count;
}

static void stop_core1(void)
{
	longest_step = 0U;
	CONTROL = CONTROL_CLOCK | CONTROL_STALL;
	BARRIER();
	wait_clocks(1000U);
	print_line(0U, "it runs while it is stalled:", is_alive());
	FROM_CPU(3U) = 1U;
	wait_clocks(1000U);
	print_line(0U, "interrupts that it has taken:", knocks());
	CONTROL = CONTROL_CLOCK;
	BARRIER();
	print_line(0U, "it runs again:", is_alive());
	print_line(0U, "interrupts that it has taken:", knocks());
	print_line(0U, "it has started:", starts);
	print_line(0U, "its CCOUNT went on in between:", (longest_step > 10000U) ? 1U : 0U);
	CONTROL = CONTROL_CLOCK | CONTROL_RESET;
	BARRIER();
	wait_clocks(1000U);
	print_line(0U, "it runs in its reset:", is_alive());
	MAP(1U, SOURCE_FROM_CPU + 3U) = KNOCK_INTERRUPT;
	FROM_CPU(3U) = 1U;		/* before the core begins */
	CONTROL = CONTROL_CLOCK;
	BARRIER();
	print_line(0U, "it runs after it:", is_alive());
	print_line(0U, "it has started:", starts);
	print_line(0U, "its CCOUNT began near 0:", (first_ccount < 2000U) ? 1U : 0U);
	print_line(0U, "it saw the interrupt from the start:", (first_interrupts >> KNOCK_INTERRUPT) & 1U);
	print_line(0U, "interrupts that it has taken:", knocks());
}

/* What ESP-IDF does with the other core before a restart */
static void stop_core1_by_rtc(void)
{
	uint32_t options = RTC_OPTIONS;

	RTC_STALL = RTC_STALL_C1;
	BARRIER();
	print_line(0U, "it runs with half of the RTC controller's stall:", is_alive());
	RTC_OPTIONS = options | RTC_STALL_C0;
	BARRIER();
	wait_clocks(1000U);
	print_line(0U, "it runs with both halves:", is_alive());
	RTC_OPTIONS = options | RTC_STALL_C0 | RTC_RESET_CORE1;
	BARRIER();
	wait_clocks(1000U);
	print_line(0U, "it runs after a reset in the stall:", is_alive());
	RTC_STALL = 0U;
	RTC_OPTIONS = options;
	BARRIER();
	print_line(0U, "it runs after the stall:", is_alive());
	print_line(0U, "it has started:", starts);
	RTC_OPTIONS = options | RTC_RESET_CORE1;
	BARRIER();
	print_line(0U, "it runs after a reset:", is_alive());
	print_line(0U, "it has started:", starts);
	print_line(0U, "the cause of its reset:", (RTC_CAUSES >> 6) & 63U);
}

/* Core 1 sleeps for ever. A stall does not wake it. */
static void stop_sleeping_core1(void)
{
	wait_clocks(1000U);
	CONTROL = CONTROL_CLOCK | CONTROL_STALL;
	BARRIER();
	wait_clocks(1000U);
	CONTROL = CONTROL_CLOCK;
	BARRIER();
	wait_clocks(1000U);
	print_line(0U, "times that it began to sleep:", wakes);
}
#endif

int main(void)
{
	TIMG0(0x48U) = 0U;		/* the watchdog that guards the start from flash */
	SYSTIMER(0x00U) = 0x40000000U;
	UART(0x78U) = 0x03500000U;	/* 80 MHz / 87: 921600 baud */
	UART(0x14U) = 87U;
	UART(0x24U) = 8U << 10;		/* an interrupt when less than 8 characters wait */
	clear(0U);
	start_core1();
#ifdef STOP_CORE1
	stop_core1();
	stop_core1_by_rtc();
#endif
	step = 1U;
	alarms(0U);
	timer(0U);
	step = 2U;
	while (done != 2U) {
	}
	step = 3U;
	calls(0U);
	print_calls(0U);
	step = 4U;
	while (done != 4U) {
	}
#ifdef STOP_CORE1
	stop_sleeping_core1();
#endif
	print_text(0U, "S3 end\n");
	return 0;
}
