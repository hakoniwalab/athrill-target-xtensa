/*
 * The clocks that the program can select for the CPU, measured with the system
 * timer, which does not follow them: how fast CCOUNT goes, and when a timer of
 * the processor wakes it from a waiti.
 */
#include "board.h"

#define SYSTIMER(offset) REGISTER(0x60023000U + (offset))
#define CPU_PER_CONF REGISTER(0x600c0010U)
#define SYSCLK_CONF REGISTER(0x600c0060U)
#define FROM_PLL (1U << 10)
#define FROM_RC_FAST (2U << 10)
#define PLL_480_MHZ (1U << 2)
#define TIMER0 6U		/* level 1 */
#define DEBUGGER_STATUS 0x10200cU

static uint32_t microseconds(void)
{
	SYSTIMER(0x04U) = 1U << 30;
	while ((SYSTIMER(0x04U) & (1U << 29)) == 0U) {
	}
	return SYSTIMER(0x44U) / 16U;
}

static inline uint32_t cycles(void)
{
	uint32_t count;

	READ_SPECIAL(ccount, count);
	return count;
}

/* Rounded: a look at the clocks takes a few instructions. */
static void measure(const char *name, uint32_t source, uint32_t period, uint32_t mhz)
{
	static uint32_t nothing;
	uint32_t begin;
	uint32_t count;
	uint32_t enabled;
	uint32_t time;

	count = cycles();
	SYSCLK_CONF = 1U;		/* the crystal, while the PLL's part changes */
	CPU_PER_CONF = 8U | period;
	SYSCLK_CONF = source;
	BARRIER();
	count = cycles() - count;
	print_line(0U, name, mhz);
	print_line(0U, "  CCOUNT goes on over the change:", (count < 100U) ? 1U : 0U);

	begin = microseconds();
	count = cycles();
	do {
		time = microseconds() - begin;
	} while (time < 2000U);
	count = cycles() - count;
	print_line(0U, "  MHz by CCOUNT:", (count + (time / 2U)) / time);

	begin = microseconds();
	WRITE_SPECIAL(ccompare0, cycles() + (2000U * mhz));
	cores[0].lines[TIMER0] = (struct line){ 0U, (uint32_t)&nothing, 0U, 1U };
	READ_SPECIAL(intenable, enabled);
	WRITE_SPECIAL(intenable, enabled | (1U << TIMER0));
	wait_for(0U, TIMER0, 1U);
	time = microseconds() - begin;
	print_line(0U, "  units of 100 us until the timer:", (time + 50U) / 100U);
}

int main(void)
{
	uint32_t status = 1U;

	REGISTER(0x6001f048U) = 0U;	/* the watchdog that guards the start from flash */
	SYSTIMER(0x00U) = 0x40000000U;
	UART(0x78U) = 0x03500000U;	/* 80 MHz / 87: 921600 baud */
	UART(0x14U) = 87U;
	UART(0x24U) = 8U << 10;
	clear(0U);
	measure("crystal / 2:", 1U, 0U, 20U);
	measure("crystal:", 0U, 0U, 40U);
	measure("PLL of 480 MHz:", FROM_PLL, PLL_480_MHZ, 80U);
	measure("PLL of 480 MHz:", FROM_PLL, PLL_480_MHZ | 1U, 160U);
	measure("PLL of 480 MHz:", FROM_PLL, PLL_480_MHZ | 2U, 240U);
	measure("PLL of 320 MHz:", FROM_PLL, 1U, 160U);
	measure("RC_FAST / 7:", FROM_RC_FAST | 6U, 0U, 3U);	/* 2.5 */
	__asm__ volatile("wer %0, %1" : : "r"(status), "r"(DEBUGGER_STATUS));
	__asm__ volatile("rer %0, %1" : "=r"(status) : "r"(DEBUGGER_STATUS));
	print_line(0U, "a debugger is there:", status);
	print_text(0U, "S3 end\n");
	return 0;
}
