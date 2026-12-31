/* SPDX-License-Identifier: MIT */
/* The UART takes 2610 clocks for a character. Keep the loops here explicit. */
#include "../board/board.h"

uint32_t core1_stack[2048] __attribute__((aligned(16)));
static volatile uint32_t word;

static uint32_t cycles(void)
{
	uint32_t value;

	READ_SPECIAL(ccount, value);
	return value;
}

static void rate(void)
{
	REGISTER(0x600c0060U) = 1U;	/* 20 MHz */
#if !defined(POLL_memory)
#if defined(POLL_mask)
	REGISTER(0x600c0010U) = 12U;	/* 80 MHz */
#elif defined(POLL_memw)
	REGISTER(0x600c0010U) = 13U;	/* 160 MHz */
#else
	REGISTER(0x600c0010U) = 14U;	/* 240 MHz */
#endif
	REGISTER(0x600c0060U) = 1U << 10;
#endif
}

static void wait_for_uart(void)
{
	uint32_t value;
#if defined(POLL_fifo)
	/* The mask ROM waits for fewer than 128 characters in the FIFO. */
	__asm__ volatile("1: memw\n\tl32i.n %0, %1, 0\n\textui %0, %0, 16, 16\n\tand %0, %0, %2\n\tbnez %0, 1b"
		: "=&r"(value) : "r"(&UART(0x1cU)), "r"(0x380U) : "memory");
#elif defined(POLL_limit)
	uint32_t left = 200U;

	__asm__ volatile("1: l32i %0, %2, 0\n\taddi %1, %1, -1\n\tbeqz %1, 2f\n\tbbsi %0, 4, 1b\n2:"
		: "=&r"(value), "+r"(left) : "r"(&UART(0x6cU)) : "memory");
	word = left == 0U;
#elif defined(POLL_live)
	/* The divider has no promise of stability from the model. */
	uint32_t divider;

	__asm__ volatile("1: l32i %0, %2, 0x6c\n\tl32i %1, %2, 0x14\n\tbbsi %0, 4, 1b"
		: "=&r"(value), "=&r"(divider) : "r"(&UART(0U)) : "memory");
#elif defined(POLL_store)
	__asm__ volatile("1: l32i %0, %1, 0\n\ts32i %0, %2, 0\n\tbbsi %0, 4, 1b"
		: "=&r"(value) : "r"(&UART(0x6cU)), "r"(&word) : "memory");
#elif defined(POLL_memw)
	__asm__ volatile("1: memw\n\tl32i %0, %1, 0\n\tbbsi %0, 4, 1b"
		: "=&r"(value) : "r"(&UART(0x6cU)) : "memory");
#elif defined(POLL_mask)
	__asm__ volatile("1: l32i %0, %1, 0\n\tand %0, %0, %2\n\tbnez %0, 1b"
		: "=&r"(value) : "r"(&UART(0x6cU)), "r"(16U) : "memory");
#elif defined(POLL_short)
	__asm__ volatile("1: l32i %0, %1, 0\n\tbbsi %0, 4, 1b"
		: "=&r"(value) : "r"(&UART(0x6cU)) : "memory");
#else
	/* The interrupt handler or the other core can end the wait early. */
	uint32_t flag;

	__asm__ volatile("1: l32i %0, %2, 0\n\tl32i %1, %3, 0\n\tbnez %1, 2f\n\tbbsi %0, 4, 1b\n2:"
		: "=&r"(value), "=&r"(flag) : "r"(&UART(0x6cU)), "r"(&word) : "memory");
#endif
}

#if defined(POLL_sleep) || defined(POLL_write) || defined(POLL_both)
static volatile uint32_t started;
static volatile uint32_t finished_poll;

static void core1(void)
{
	started = 1U;
#ifdef POLL_write
	uint32_t start = cycles();

	while (cycles() - start < 500U) {
	}
	word = 1U;
#elif defined(POLL_both)
	wait_for_uart();
#endif
	finished_poll = 1U;
	for (;;) {
		__asm__ volatile("waiti 15");
	}
}
#endif

int main(void)
{
	uint32_t start;
	uint32_t elapsed;

	REGISTER(0x6001f048U) = 0U;
	rate();
	UART(0x78U) = 0x03500000U;
	UART(0x14U) = 87U;
	UART(0x24U) = 1U << 10;
	clear(0U);
	UART(0U) = 'S';
#ifdef POLL_fifo
	for (uint32_t i = 0U; i < 128U; i++) {
		UART(0U) = '.';
	}
#elif defined(POLL_timer)
	cores[0].lines[6] = (struct line){ 0U, (uint32_t)&word, 1U, 1U };
	WRITE_SPECIAL(ccompare0, cycles() + 500U);
	WRITE_SPECIAL(intenable, 1U << 6);
#elif defined(POLL_uart)
	UART(0U) = '3';
	UART(0x10U) = 2U;
	take(0U, SOURCE_UART0, UART_INTERRUPT, (uint32_t)&word, 1U, 1U);
	UART(0x0cU) = 2U;
#elif defined(POLL_sleep) || defined(POLL_write) || defined(POLL_both)
	REGISTER(0x600c0004U) = (uint32_t)core1;
	REGISTER(0x600c0000U) = 2U;
	while (!started) {
	}
#endif
	start = cycles();
	wait_for_uart();
	elapsed = cycles() - start;
#ifdef POLL_fifo
	/* Make room for the result. */
	while (cycles() - start < 20000U) {
	}
#endif
#if defined(POLL_sleep) || defined(POLL_write) || defined(POLL_both)
	while (!finished_poll) {
	}
#endif
	UART(0U) = '0' + word;
	for (int bit = 12; bit >= 0; bit -= 4) {
		UART(0U) = "0123456789abcdef"[(elapsed >> bit) & 15U];
	}
	UART(0U) = '\n';
	return 0;
}
