/*
 * How a peripheral's interrupt line reaches a core: each of the 32 interrupts
 * with one of the four sources that a program raises itself, the NMI at each
 * interrupt level, and what a change of the interrupt matrix does.
 */
#include <stdint.h>

#define WORDS 9
#define ROWS 87U

extern const uint32_t words;
extern const uint32_t blocks;
const uint32_t words = WORDS;
const uint32_t blocks = ROWS;
uint32_t results[ROWS][64];

struct seen {
	uint32_t entries;
	uint32_t level;
	uint32_t interrupt;
	uint32_t ps;
	uint32_t lower_at;
};
extern volatile struct seen seen;

#define WRITE_SPECIAL(name, value) __asm__ volatile("wsr." #name " %0\n\trsync" : : "r"((uint32_t)(value)))
#define READ_SPECIAL(name, value) __asm__ volatile("rsr." #name " %0" : "=r"(value))

#define REGISTER(address) (*(volatile uint32_t *)(address))
#define FROM_CPU(n) REGISTER(0x600c0030U + (4U * (n)))
#define FIRST_SOURCE 79U
#define SOURCES 99U
#define MAP(core, source) REGISTER(0x600c2000U + (0x800U * (core)) + (4U * (source)))
#define STATUS(core, word) REGISTER(0x600c218cU + (0x800U * (core)) + (4U * (word)))
#define NMI 14U
#ifndef NMI_ENABLED		/* 0: the results have to be the same */
#define NMI_ENABLED 1U
#endif
#define NOWHERE 16U
#define OTHER 1U
#define USER_LEVEL0 0x40020U

static uint32_t row;

static void add(uint32_t a, uint32_t b, uint32_t c, uint32_t d, uint32_t e)
{
	results[row][0] = row;
	results[row][1] = a;
	results[row][2] = b;
	results[row][3] = c;
	results[row][4] = d;
	results[row][5] = e;
	results[row][6] = (seen.entries << 8) + seen.level;
	results[row][7] = seen.interrupt;
	results[row][8] = seen.ps;
	row++;
	seen.entries = 0U;
	seen.level = 0U;
	seen.interrupt = 0U;
	seen.ps = 0U;
}

static void put(volatile uint32_t *address, uint32_t value)
{
	*address = value;
	__asm__ volatile("memw");
	(void)*address;
	__asm__ volatile("nop\n\tnop\n\tnop\n\tnop");
}

/* INTERRUPT without the timers, whose CCOMPARE nobody has set */
static uint32_t interrupts(void)
{
	uint32_t value;

	READ_SPECIAL(interrupt, value);
	return value & ~0x00018040U;
}

static void one_interrupt(uint32_t number, uint32_t enabled)
{
	uint32_t raised;
	uint32_t cleared;
	uint32_t lowered;

	seen.lower_at = 3U;
	if ((number == NMI) && (enabled == 0U)) {
		WRITE_SPECIAL(ps, USER_LEVEL0 + 7U);	/* only its level keeps the NMI away */
	}
	put(&MAP(0U, FIRST_SOURCE), number);
	WRITE_SPECIAL(intclear, 0xffffffffU);
	WRITE_SPECIAL(intenable, enabled << number);
	put(&FROM_CPU(0U), 1U);
	raised = interrupts();
	WRITE_SPECIAL(intclear, 0xffffffffU);
	cleared = interrupts();
	put(&FROM_CPU(0U), 0U);
	lowered = interrupts();
	WRITE_SPECIAL(intenable, 0U);
	WRITE_SPECIAL(ps, USER_LEVEL0);
	add(MAP(0U, FIRST_SOURCE), raised, cleared, lowered, 0U);
	put(&MAP(0U, FIRST_SOURCE), NOWHERE);
}

/* Without INTCLEAR a rise stays. With it, the line itself does not bring the interrupt again. */
static void kept(uint32_t number)
{
	uint32_t raised;
	uint32_t lowered;
	uint32_t again;
	uint32_t other;

	put(&MAP(0U, FIRST_SOURCE), number);
	WRITE_SPECIAL(intclear, 0xffffffffU);
	put(&FROM_CPU(0U), 1U);
	put(&FROM_CPU(0U), 0U);
	lowered = interrupts();
	put(&FROM_CPU(0U), 1U);
	raised = interrupts();
	WRITE_SPECIAL(intclear, 0xffffffffU);
	put(&MAP(0U, FIRST_SOURCE + 1U), number);
	put(&FROM_CPU(1U), 1U);			/* the line is high already */
	again = interrupts();
	put(&MAP(0U, FIRST_SOURCE + 2U), OTHER);
	put(&FROM_CPU(2U), 1U);			/* a change of another line */
	other = interrupts() & (1U << number);
	put(&FROM_CPU(2U), 0U);
	put(&MAP(0U, FIRST_SOURCE + 2U), NOWHERE);
	put(&FROM_CPU(0U), 0U);
	put(&MAP(0U, FIRST_SOURCE + 1U), NOWHERE);
	put(&MAP(0U, FIRST_SOURCE + 1U), number);	/* a new rise */
	add(lowered, raised, again, interrupts(), STATUS(0U, 2U) + ((other != 0U) ? 1U : 0U));
	put(&FROM_CPU(1U), 0U);
	put(&MAP(0U, FIRST_SOURCE), NOWHERE);
	put(&MAP(0U, FIRST_SOURCE + 1U), NOWHERE);
	WRITE_SPECIAL(intclear, 0xffffffffU);
}

static void nmi(uint32_t ps, uint32_t lower_at)
{
	uint32_t entries;

	WRITE_SPECIAL(intenable, NMI_ENABLED << NMI);
	seen.lower_at = lower_at;
	WRITE_SPECIAL(ps, ps);
	put(&MAP(0U, FIRST_SOURCE), NMI);
	put(&FROM_CPU(0U), 1U);
	entries = seen.entries;
	put(&FROM_CPU(0U), 0U);
	WRITE_SPECIAL(ps, USER_LEVEL0);
	WRITE_SPECIAL(intenable, 0U);
	add(ps, entries, interrupts(), seen.entries, lower_at);
	put(&MAP(0U, FIRST_SOURCE), NOWHERE);
	WRITE_SPECIAL(intclear, 0xffffffffU);
}

int main(void)
{
	uint32_t source;
	uint32_t map = 0U;
	uint32_t other = 0U;

	WRITE_SPECIAL(intenable, 0U);
	for (source = 0U; source < SOURCES; source++) {
		map += (MAP(0U, source) == NOWHERE) ? 1U : 0U;
		other += (MAP(1U, source) == NOWHERE) ? 1U : 0U;
	}
	add(map, other, 0U, 0U, 0U);
	for (source = 0U; source < SOURCES; source++) {
		MAP(0U, source) = NOWHERE;
		MAP(1U, source) = NOWHERE;
	}
	WRITE_SPECIAL(ps, USER_LEVEL0);
	for (uint32_t number = 0U; number < 32U; number++) {
		one_interrupt(number, 0U);
	}
	for (uint32_t number = 0U; number < 32U; number++) {
		one_interrupt(number, 1U);
	}
	kept(0U);
	kept(10U);
	kept(22U);
	for (uint32_t level = 1U; level < 16U; level++) {
		nmi(USER_LEVEL0 + level, 1U);
	}
	nmi(USER_LEVEL0, 1U);
	nmi(USER_LEVEL0, 3U);
	nmi(USER_LEVEL0 + 0x10U, 1U);
	nmi(USER_LEVEL0 + 0x1fU, 1U);
	return 0;
}
