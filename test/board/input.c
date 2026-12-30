/*
 * A line that is typed on UART0 comes back, each character one higher. Core 0
 * looks away first, so that the 128 places of the UART are full, and then only
 * reads until the end of the line. It sleeps until the interrupt of a character.
 */
#include "board.h"

#define LONGEST 1000U
#define RECEIVED 1U		/* UART_RXFIFO_FULL_INT */

static char line[LONGEST];

static void put(uint32_t c)
{
	while (((UART(0x1cU) >> 16) & 0x3ffU) >= 100U) {
	}
	UART(0U) = c;
}

static void put_text(const char *text)
{
	while (*text != '\0') {
		put((uint32_t)*text++);
	}
}

int main(void)
{
	uint32_t count = 0U;
	uint32_t i;
	uint32_t start;
	uint32_t now;
	uint32_t ps;

	REGISTER(0x6001f048U) = 0U;	/* the watchdog that guards the start from flash */
	UART(0x78U) = 0x03500000U;	/* 80 MHz / 87: 921600 baud */
	UART(0x14U) = 87U;
	UART(0x24U) = 0U;		/* an interrupt when more than 0 characters are there */
	UART(0x0cU) = RECEIVED;
	MAP(0U, SOURCE_UART0) = UART_INTERRUPT;
	__asm__ volatile("rsil %0, 5" : "=r"(ps));
	put_text("S3 ready\n");
	READ_SPECIAL(ccount, start);
	do {				/* 5 ms: 300 characters take 3.3 */
		READ_SPECIAL(ccount, now);
	} while ((now - start) < (240U * 5000U));
	do {
		while ((UART(0x1cU) & 0x3ffU) == 0U) {
			WRITE_SPECIAL(intenable, 1U << UART_INTERRUPT);
			__asm__ volatile("waiti 0\n\trsil %0, 5" : "=r"(ps));
		}
		line[count++] = (char)UART(0U);
	} while ((line[count - 1U] != '\n') && (count < LONGEST));
	for (i = 0U; i < (count - 1U); i++) {
		put((uint32_t)line[i] + 1U);
	}
	put_text("\nS3 end\n");
	return 0;
}
