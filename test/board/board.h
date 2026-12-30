/*
 * What the programs of this folder share: interrupts that handlers.S counts,
 * and lines that UART0 prints with its interrupts.
 */
#ifndef BOARD_H
#define BOARD_H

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

#define REGISTER(address) (*(volatile uint32_t *)(address))
#define UART(offset) REGISTER(0x60000000U + (offset))
#define MAP(core, source) REGISTER(0x600c2000U + (0x800U * (core)) + (4U * (source)))
#define SOURCE_UART0 27U
#define NOWHERE 16U

#define WRITE_SPECIAL(name, value) __asm__ volatile("wsr." #name " %0\n\trsync" : : "r"(value))
#define READ_SPECIAL(name, value) __asm__ volatile("rsr." #name " %0" : "=r"(value))
#define BARRIER() __asm__ volatile("memw" : : : "memory")

#define UART_INTERRUPT 27U	/* level 3 */

/* waiti until the counter is there. Nothing is lost between the look and the waiti. */
static inline void wait_for(uint32_t core, uint32_t interrupt, uint32_t count)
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

static inline void take(uint32_t core, uint32_t source, uint32_t interrupt, uint32_t address, uint32_t value, uint32_t limit)
{
	uint32_t enabled;

	cores[core].lines[interrupt] = (struct line){ 0U, address, value, limit };
	MAP(core, source) = interrupt;
	BARRIER();
	READ_SPECIAL(intenable, enabled);
	WRITE_SPECIAL(intenable, enabled | (1U << interrupt));
}

/* The core's lines, as interrupts of the UART on that core */
static inline void print_text(uint32_t core, const char *text)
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

static inline char *add_text(char *at, const char *text)
{
	while (*text != '\0') {
		*at++ = *text++;
	}
	return at;
}

static inline char *add_number(char *at, uint32_t number)
{
	if (number >= 10U) {
		at = add_number(at, number / 10U);
	}
	*at++ = (char)('0' + (number % 10U));
	return at;
}

static inline void print_line(uint32_t core, const char *name, uint32_t number)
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

static inline void clear(uint32_t core)
{
	uint32_t source;

	for (source = 0U; source < 99U; source++) {
		MAP(core, source) = NOWHERE;
	}
	WRITE_SPECIAL(misc0, &cores[core]);
	WRITE_SPECIAL(intenable, 0U);
	WRITE_SPECIAL(ps, 0x40020U);
}

#endif
