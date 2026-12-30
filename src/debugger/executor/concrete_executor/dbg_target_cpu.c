#include "concrete_executor/target/dbg_target_cpu.h"
#include "cpu.h"
#include <stdio.h>

void dbg_target_print_cpu(uint32 id)
{
	const TargetCoreType *core = &virtual_cpu.cores[id].core;
	uint32 i;

	printf("***CPU<%u> Xtensa***\n", id);
	printf("PC  0x%08x PS  0x%08x SAR 0x%08x WINDOWBASE %u WINDOWSTART 0x%04x\n", core->reg.pc, core->reg.ps,
		core->reg.sar, core->reg.window_base, core->reg.window_start);
	printf("LBEG 0x%08x LEND 0x%08x LCOUNT %u\n", core->reg.lbeg, core->reg.lend, core->reg.lcount);
	for (i = 0U; i < XTENSA_WINDOW_NUM; i++) {
		printf("a%-2u 0x%08x%c", i, core->reg.ar[xtensa_ar_index(core, i)], ((i % 4U) == 3U) ? '\n' : ' ');
	}
}

void cpu_debug_print_mpu_status(uint32 id)
{
	(void)id;
}
