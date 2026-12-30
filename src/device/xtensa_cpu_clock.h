/*
 * The clock of the CPU. Both cores have the rate that the program selects,
 * the devices and the machine's clock keep DEVICE_CPU_FREQ. A core works in
 * cycles: TargetCoreType.clock, and with it CCOUNT and the timers.
 */
#ifndef ATHRILL_XTENSA_CPU_CLOCK_H
#define ATHRILL_XTENSA_CPU_CLOCK_H

#include "std_types.h"
#include <stdint.h>

/* All 0: a cycle in each clock from the beginning */
typedef struct {
	/* step cycles in period clocks. Both 0: a cycle in each clock, and the rest is that of the last slower rate */
	uint32 step;
	uint32 period;
	uint32 part;		/* of a cycle, in 1 / period */
	uint64 clock;
	uint64 cycles;		/* that have begun with this clock */
	uint64 behind;		/* at a cycle in each clock: how many fewer cycles than clocks there were */
	std_bool warned;
} XtensaCpuClock;

/* From now on. A rate above that of the machine is the machine's. */
void xtensa_cpu_clock_set(XtensaCpuClock *cpu, uint64 clock, uint64 cpu_hz, uint64 machine_hz);
uint64 xtensa_cpu_clock_cycles(const XtensaCpuClock *cpu, uint64 clock);

/* At a slower rate, period is not 0: */

/* Goes on to a clock. FALSE: no cycle begins in it, and the cores wait. */
std_bool xtensa_cpu_clock_advance(XtensaCpuClock *cpu, uint64 clock);
/* The clocks from now until so many cycles have begun */
uint64 xtensa_cpu_clock_until(const XtensaCpuClock *cpu, uint64 cycles);

#endif
