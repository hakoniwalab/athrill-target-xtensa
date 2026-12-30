/*
 * Both cores of the ESP32-S3 with its UART, system timer, timer group and
 * interrupt matrix. Core 0 starts core 1. Each core has its own interrupts and
 * prints its own lines, with interrupts of the UART. What is printed does not
 * depend on how fast the program runs.
 *
 * With STOP_CORE1 core 0 also stalls core 1 and resets it, which esp-emu does
 * not have.
 */
#include <stdint.h>

struct line {			/* handlers.S */
	volatile uint32_t count;
	uint32_t address;
	uint32_t value;
	uint32_t limit;
};

struct core {
	const char *volatile text;
	uint32_t exception[7];	/* EXCCAUSE, EPC1, EXCVADDR */
	uint32_t saved[3][8];
	struct line lines[32];
};

static struct core cores[2];
uint32_t core1_stack[2048] __attribute__((aligned(16)));

#define REGISTER(address) (*(volatile uint32_t *)(address))
#define UART(offset) REGISTER(0x60000000U + (offset))
#define SYSTIMER(offset) REGISTER(0x60023000U + (offset))
#define TIMG0(offset) REGISTER(0x6001f000U + (offset))
#define TIMG1(offset) REGISTER(0x60020000U + (offset))
#define CONTROL REGISTER(0x600c0000U)
#define CONTROL_STALL 1U
#define CONTROL_CLOCK 2U
#define CONTROL_RESET 4U
#define MESSAGE REGISTER(0x600c0004U)
#define FROM_CPU_ADDRESS(n) (0x600c0030U + (4U * (n)))
#define FROM_CPU(n) REGISTER(FROM_CPU_ADDRESS(n))
#define MAP(core, source) REGISTER(0x600c2000U + (0x800U * (core)) + (4U * (source)))
#define SOURCE_UART0 27U
#define SOURCE_TIMG0 50U
#define SOURCE_SYSTIMER 57U
#define SOURCE_FROM_CPU 79U
#define NOWHERE 16U

#define WRITE_SPECIAL(name, value) __asm__ volatile("wsr." #name " %0\n\trsync" : : "r"(value))
#define READ_SPECIAL(name, value) __asm__ volatile("rsr." #name " %0" : "=r"(value))
#define BARRIER() __asm__ volatile("memw" : : : "memory")

/* Interrupts of levels 1, 2 and 3 that follow their line */
#define UART_INTERRUPT 27U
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

/* waiti until the counter is there. Nothing is lost between the look and the waiti. */
static void wait_for(uint32_t core, uint32_t interrupt, uint32_t count)
{
	uint32_t ps;

	for (;;) {
		__asm__ volatile("rsil %0, 5" : "=r"(ps));
		if (cores[core].lines[interrupt].count >= count) {
			break;
		}
		__asm__ volatile("waiti 0" : : : "memory");
	}
	WRITE_SPECIAL(ps, ps);
}

static void take(uint32_t core, uint32_t source, uint32_t interrupt, uint32_t address, uint32_t value, uint32_t limit)
{
	uint32_t enabled;

	cores[core].lines[interrupt] = (struct line){ 0U, address, value, limit };
	MAP(core, source) = interrupt;
	BARRIER();
	READ_SPECIAL(intenable, enabled);
	WRITE_SPECIAL(intenable, enabled | (1U << interrupt));
}

/* The core's lines, as interrupts of the UART on that core */
static void print_text(uint32_t core, const char *text)
{
	uint32_t enabled;

	cores[core].text = text;
	take(core, SOURCE_UART0, UART_INTERRUPT, 0U, 0U, 0U);
	UART(0x0cU) = 2U;		/* UART_TXFIFO_EMPTY_INT */
	BARRIER();
	while (cores[core].text != 0) {
		__asm__ volatile("" : : : "memory");
	}
	READ_SPECIAL(intenable, enabled);
	WRITE_SPECIAL(intenable, enabled & ~(1U << UART_INTERRUPT));
	MAP(core, SOURCE_UART0) = NOWHERE;
	BARRIER();
}

static char *add_text(char *at, const char *text)
{
	while (*text != '\0') {
		*at++ = *text++;
	}
	return at;
}

static char *add_number(char *at, uint32_t number)
{
	if (number >= 10U) {
		at = add_number(at, number / 10U);
	}
	*at++ = (char)('0' + (number % 10U));
	return at;
}

static void print_line(uint32_t core, const char *name, uint32_t number)
{
	static char text[2][128];
	char *at = add_text(text[core], "S3 core ");

	at = add_number(at, core);
	at = add_text(at, ": ");
	at = add_text(at, name);
	at = add_text(at, " ");
	at = add_number(at, number);
	at = add_text(at, "\n");
	*at = '\0';
	print_text(core, text[core]);
}

static void clear(uint32_t core)
{
	uint32_t source;

	for (source = 0U; source < 99U; source++) {
		MAP(core, source) = NOWHERE;
	}
	WRITE_SPECIAL(misc0, &cores[core]);
	WRITE_SPECIAL(intenable, 0U);
	WRITE_SPECIAL(ps, 0x40020U);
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
