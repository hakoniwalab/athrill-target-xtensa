/*
 * What two cores share, and what each has for itself, while the timers of
 * both interrupt them. Core 0 then collects the results.
 */
#include <stdint.h>

#define WORDS 7
#define COPY_ROWS 25U	/* of test/window with interrupts */
#define ROWS 6U

extern const uint32_t words;
extern const uint32_t blocks;
const uint32_t words = WORDS;
const uint32_t blocks = (2U * COPY_ROWS) + ROWS;
uint32_t results[(2U * COPY_ROWS) + ROWS][64];

extern const uint32_t core0_results[COPY_ROWS][64];
extern const uint32_t core1_results[COPY_ROWS][64];

#define WRITE_SPECIAL(name, value) __asm__ volatile("wsr." #name " %0\n\trsync" : : "r"((uint32_t)(value)))
#define READ_SPECIAL(name, value) __asm__ volatile("rsr." #name " %0" : "=r"(value))
#define SOFTWARE_LEVEL1 (1U << 7)
#define TIMERS ((1U << 6) | (1U << 16))

static uint32_t shared[ROWS][WORDS];
static volatile uint32_t arrived[2];
static volatile uint32_t sum;
static volatile uint32_t lock;
static volatile uint32_t inside;
static volatile uint32_t guarded[2];
static volatile uint32_t turn;
static volatile uint32_t history;

/* The word becomes desired if it is expected; the result is what it was. */
static uint32_t compare_and_swap(volatile uint32_t *word, uint32_t expected, uint32_t desired)
{
	__asm__ volatile("wsr.scompare1 %[e]\n\ts32c1i %[d], %[w], 0"
		: [d] "+r"(desired) : [e] "r"(expected), [w] "r"(word) : "memory");
	return desired;
}

/* Until both cores are at the same step; the timers wake a core that sleeps. */
static void meet(uint32_t core, uint32_t step)
{
	arrived[core] = step;
	while (arrived[core ^ 1U] < step) {
		__asm__ volatile("waiti 0");
	}
}

/* The special registers of one core are not those of the other. */
static void own_registers(uint32_t core, uint32_t prid, uint32_t *row)
{
	uint32_t threadptr;

	WRITE_SPECIAL(misc2, 0x1000U + core);
	WRITE_SPECIAL(scompare1, 0x2000U + core);
	__asm__ volatile("wur.threadptr %0" : : "r"(0x3000U + core));
	if (core == 0U) {
		WRITE_SPECIAL(intset, SOFTWARE_LEVEL1);
	}
	meet(core, 1U);
	row[0] = prid;
	READ_SPECIAL(misc2, row[1]);
	READ_SPECIAL(scompare1, row[2]);
	__asm__ volatile("rur.threadptr %0" : "=r"(threadptr));
	row[3] = threadptr;
	READ_SPECIAL(interrupt, row[4]);
	row[4] &= SOFTWARE_LEVEL1;
	READ_SPECIAL(vecbase, row[5]);
	meet(core, 2U);
	WRITE_SPECIAL(intclear, SOFTWARE_LEVEL1);
	row[5] = (row[5] >> 10) & 1U;	/* the tables follow each other */
}

/* Both add to one word; the result is how often the other one was faster. */
static uint32_t add_together(void)
{
	uint32_t failed = 0U;

	for (uint32_t i = 1U; i <= 5000U; i++) {
		uint32_t before = sum;

		for (;;) {
			uint32_t found = compare_and_swap(&sum, before, before + i);

			if (found == before) {
				break;
			}
			before = found;
			failed++;
		}
	}
	return failed;
}

/* Two words that only the owner of the lock may change; the result is how often both were inside. */
static uint32_t change_guarded(uint32_t core)
{
	uint32_t wrong = 0U;

	for (uint32_t i = 0U; i < 3000U; i++) {
		while (compare_and_swap(&lock, 0U, core + 1U) != 0U) {
		}
		__asm__ volatile("memw");
		wrong += inside;
		inside++;
		guarded[0] = guarded[0] + 1U;
		guarded[1] = guarded[1] + (guarded[0] * 3U);
		inside--;
		__asm__ volatile("memw");
		lock = 0U;
	}
	return wrong;
}

/* The cores in turns */
static void in_turns(uint32_t core)
{
	for (uint32_t i = 0U; i < 1000U; i++) {
		while ((turn & 1U) != core) {
		}
		history = (history * 31U) + (i << core) + core;
		turn = turn + 1U;
	}
}

/* Each core has its FPU. */
static uint32_t own_floats(uint32_t core)
{
	union {
		float value;
		uint32_t bits;
	} both = {1.0F + (float)core};
	float step = 1.0F / (3.0F + (float)core);

	for (uint32_t i = 0U; i < 4000U; i++) {
		both.value = (both.value * 1.0009765625F) + step;
		if (both.value > 100.0F) {
			both.value /= 77.0F;
		}
	}
	return both.bits;
}

void main(uint32_t prid)
{
	uint32_t core = (prid >> 1) & 1U;
	uint32_t ccount;

	WRITE_SPECIAL(cpenable, 1U);
	READ_SPECIAL(ccount, ccount);
	WRITE_SPECIAL(ccompare0, ccount + 1000U);
	WRITE_SPECIAL(ccompare2, ccount + 1000U);
	WRITE_SPECIAL(intenable, TIMERS);
	WRITE_SPECIAL(ps, 0x40020U);

	own_registers(core, prid, shared[core]);
	meet(core, 3U);
	shared[2][core] = add_together();
	meet(core, 4U);
	shared[3][core] = change_guarded(core);
	meet(core, 5U);
	in_turns(core);
	shared[4][core] = own_floats(core);
	meet(core, 6U);
	WRITE_SPECIAL(intenable, 0U);
	if (core == 1U) {
		return;
	}
	shared[2][0] = (shared[2][0] != 0U) && (shared[2][1] != 0U);	/* there was a contest */
	shared[2][1] = sum;
	shared[3][2] = guarded[0];
	shared[3][3] = guarded[1];
	shared[5][0] = turn;
	shared[5][1] = history;
	for (uint32_t word = 0U; word < WORDS; word++) {
		for (uint32_t row = 0U; row < COPY_ROWS; row++) {
			results[row][word] = core0_results[row][word];
			results[COPY_ROWS + row][word] = core1_results[row][word];
		}
		for (uint32_t row = 0U; row < ROWS; row++) {
			results[(2U * COPY_ROWS) + row][word] = shared[row][word];
		}
	}
}
