/* See xtensa_cpu_clock.h. */
#include "xtensa_cpu_clock.h"
#include <stdio.h>

static uint64 common_divisor(uint64 a, uint64 b)
{
	while (b != 0U) {
		uint64 rest = a % b;

		a = b;
		b = rest;
	}
	return a;
}

/* The cycles, and in part what is left over. In two steps, because the product may not fit. */
static uint64 cycles_of(const XtensaCpuClock *cpu, uint64 clocks, uint32 *part)
{
	uint64 rest = ((clocks % cpu->period) * cpu->step) + cpu->part;

	*part = (uint32)(rest % cpu->period);
	return ((clocks / cpu->period) * cpu->step) + (rest / cpu->period);
}

uint64 xtensa_cpu_clock_cycles(const XtensaCpuClock *cpu, uint64 clock)
{
	uint32 part;

	return (cpu->period == 0U) ? (clock - cpu->behind) : (cpu->cycles + cycles_of(cpu, clock - cpu->clock, &part));
}

void xtensa_cpu_clock_set(XtensaCpuClock *cpu, uint64 clock, uint64 cpu_hz, uint64 machine_hz)
{
	uint64 divisor;

	cpu->cycles = xtensa_cpu_clock_cycles(cpu, clock);
	cpu->clock = clock;
	cpu->behind = clock - cpu->cycles;
	cpu->part = 0U;
	cpu->step = 0U;
	cpu->period = 0U;
	if ((cpu_hz > machine_hz) && !cpu->warned) {
		printf("WARNING: the program selects %u kHz for the CPU. It gets the %u kHz of DEVICE_CPU_FREQ.\n",
			(uint32)(cpu_hz / 1000U), (uint32)(machine_hz / 1000U));
		cpu->warned = TRUE;
	}
	if ((cpu_hz == 0U) || (cpu_hz >= machine_hz)) {
		return;
	}
	divisor = common_divisor(cpu_hz, machine_hz);
	cpu->step = (uint32)(cpu_hz / divisor);
	cpu->period = (uint32)(machine_hz / divisor);
}

std_bool xtensa_cpu_clock_advance(XtensaCpuClock *cpu, uint64 clock)
{
	uint64 clocks = clock - cpu->clock;
	uint64 begun = 0U;

	cpu->clock = clock;
	if (cpu->period == 0U) {
		begun = clocks;
	}
	else if (clocks == 1U) {
		cpu->part += cpu->step;
		if (cpu->part >= cpu->period) {
			cpu->part -= cpu->period;
			begun = 1U;
		}
	}
	else {
		begun = cycles_of(cpu, clocks, &cpu->part);
	}
	cpu->cycles += begun;
	return begun != 0U;
}

uint64 xtensa_cpu_clock_until(const XtensaCpuClock *cpu, uint64 cycles)
{
	if (cycles > (UINT64_MAX / cpu->period)) {
		return UINT64_MAX;
	}
	return ((cycles * cpu->period) - cpu->part + cpu->step - 1U) / cpu->step;
}
