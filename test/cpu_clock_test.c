/* The clock of the CPU is exact, however the clocks of the machine are divided. */
#include "xtensa_cpu_clock.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MACHINE_HZ 240000000U
#define STEPS 100000U

static void fail(const char *what, uint64 hz, uint64 clock)
{
	fprintf(stderr, "%s: %llu Hz, clock %llu\n", what, (unsigned long long)hz, (unsigned long long)clock);
	exit(1);
}

static uint32 random_number(uint32 limit)
{
	static uint32 state = 1U;

	state = (state * 1664525U) + 1013904223U;
	return (state >> 8U) % limit;
}

/* The cycles after the last one of a rate begin with that rate's change. */
static void check(XtensaCpuClock *cpu, uint64 *clock, uint64 hz)
{
	uint64 rate = (hz < MACHINE_HZ) ? hz : MACHINE_HZ;
	uint64 first_clock = *clock;
	uint64 first = xtensa_cpu_clock_cycles(cpu, *clock);
	uint64 cycles = first;
	uint32 i;

	xtensa_cpu_clock_set(cpu, *clock, hz, MACHINE_HZ);
	if ((cpu->period == 0U) != (rate == MACHINE_HZ)) {
		fail("slower, or not", hz, *clock);
	}
	for (i = 0U; i < STEPS; i++) {
		uint64 before = cycles;
		uint64 more = 1U + random_number(1000U);
		uint64 clocks;
		uint64 until;

		*clock += (random_number(2U) == 0U) ? 1U : (1U + random_number(200000U));
		clocks = *clock - first_clock;
		cycles = xtensa_cpu_clock_cycles(cpu, *clock);
		if (cycles != (first + (clocks * rate / MACHINE_HZ))) {
			fail("cycles", hz, *clock);
		}
		if (cpu->period == 0U) {
			continue;
		}
		if ((xtensa_cpu_clock_advance(cpu, *clock) != (cycles != before)) || (cpu->cycles != cycles)) {
			fail("a cycle begins, or not", hz, *clock);
		}
		until = xtensa_cpu_clock_until(cpu, more);
		if (((first + ((clocks + until) * rate / MACHINE_HZ)) < (cycles + more))
			|| ((first + ((clocks + until - 1U) * rate / MACHINE_HZ)) >= (cycles + more))) {
			fail("until", hz, *clock);
		}
	}
	if ((cpu->period != 0U) && (xtensa_cpu_clock_until(cpu, UINT64_MAX) != UINT64_MAX)) {
		fail("never", hz, *clock);
	}
}

int main(void)
{
	static const uint32 rates[] = { 240000000U, 17089U, 2500000U, 13333333U, 17500000U, 20000000U, 240000000U, 40000000U,
		80000000U, 480000000U, 160000000U, 240000000U };
	XtensaCpuClock cpu;
	uint64 clock = 0U;
	uint32 i;

	memset(&cpu, 0, sizeof(cpu));
	for (i = 0U; i < (sizeof(rates) / sizeof(rates[0])); i++) {
		check(&cpu, &clock, rates[i]);
	}
	printf("%u clocks of the CPU are exact\n", i);
	return 0;
}
