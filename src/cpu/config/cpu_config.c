/*
 * The Xtensa core behind Athrill's CPU interface: reset and the execution
 * loop.
 */
#include "cpu.h"
#include "athrill_idle_spin_halt.h"
#include "cpuemu_ops.h"
#include "std_cpu_ops.h"
#include "xtensa_exec.h"
#ifdef ATHRILL_ENABLE_JIT
#include "xtensa_jit.h"
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

ATHRILL_CPU_DEFINITION

/* j . */
static std_bool is_branch_to_self(CoreIdType core_id, AthrillAddrType pc)
{
	TargetCoreType *core = &virtual_cpu.cores[core_id].core;
	XtensaDecodedInstruction single;
	const XtensaDecodedInstruction *entry;

	return (core->reg.pc == pc) && (xtensa_fetch(core, &single, &entry) == STD_E_OK)
		&& (entry->instruction.id == XTENSA_J) && ((uint32)entry->instruction.operand[0] == pc);
}

/* No interrupt is waiting for the core. */
static std_bool halt_ready(CoreIdType core_id)
{
	const TargetCoreType *core = &virtual_cpu.cores[core_id].core;

	return core->clock < core->event_clock;
}

static const AthrillIdleSpinHaltTargetOps idle_spin_halt_ops = {
	.name = "Xtensa",
	.is_branch_to_self = is_branch_to_self,
	.halt_ready = halt_ready,
};

void xtensa_cpu_destroy(void)
{
	CpuType *cpu = &virtual_cpu;
	uint32 i;

#ifdef ATHRILL_ENABLE_JIT
	xtensa_jit_destroy(&cpu->target_state.device);
#endif
	for (i = 0U; i < cpu->core_id_num; i++) {
		xtensa_forget_code(&cpu->cores[i].core);
	}
}

void cpu_init(void)
{
	int i;

	if (cpu_config_get_core_id_num() > CPU_CONFIG_CORE_NUM) {
		printf("ERROR: -c %d: at most %d cores\n", cpu_config_get_core_id_num(), CPU_CONFIG_CORE_NUM);
		exit(1);
	}
	athrill_idle_spin_halt_register_target(&idle_spin_halt_ops);
	for (i = 0; i < cpu_config_get_core_id_num(); i++) {
		cpu_reset((CoreIdType)i);
	}
}

void cpu_reset(CoreIdType id)
{
	virtual_cpu.cores[id].core.core_id = id;
	xtensa_reset(&virtual_cpu.cores[id].core, 0U);
}

void xtensa_reset(TargetCoreType *core, uint64 clock)
{
	CoreIdType id = core->core_id;
	uint32 i;

	xtensa_forget_code(core);
	memset(core, 0, sizeof(*core));
	core->core_id = id;
	core->clock = clock;
	core->event_test = clock;
	core->reg.ccount_offset = 0U - (uint32)clock;
	core->reg.pc = XTENSA_RESET_VECTOR;
	core->reg.window_start = 1U;
	core->reg.ps = XTENSA_PS_INTLEVEL | XTENSA_PS_EXCM;
	core->reg.vecbase = XTENSA_RESET_VECBASE;
	for (i = 0U; i < XTENSA_REGION_NUM; i++) {
		core->reg.fetch_rights[i] = XTENSA_REGION_AFTER_RESET;
		core->reg.data_rights[i] = XTENSA_REGION_AFTER_RESET;
	}
	xtensa_update_window(core);
	xtensa_update_timers(core);
}

#ifdef ATHRILL_ENABLE_JIT
#define report_stop xtensa_report_stop
#else
static
#endif
void report_stop(const TargetCoreType *core, const XtensaDecodedInstruction *entry)
{
	uint32 id = entry->instruction.id;
	const char *name = (id < XTENSA_INSTRUCTION_NUM) ? xtensa_instructions[id].name : "?";

	fprintf(xtensa_diagnostics(), "XTENSA: core %u: %s: pc=0x%08x code=0x%x (%s) value=0x%x\n", (uint32)core->core_id, core->fault,
		core->reg.pc, entry->code, name, core->fault_address);
}

#define NO_JUMP 0xffffffffU	/* no program has an instruction there */

/* One instruction, one cycle */
static Std_ReturnType execute_one(CpuCoreType *cpu_core)
{
	TargetCoreType *core = &cpu_core->core;
	XtensaDecodedInstruction single;
	const XtensaDecodedInstruction *entry;
	Std_ReturnType err;

	single.code = 0U;
	single.instruction.id = XTENSA_INSTRUCTION_NUM;
	err = xtensa_fetch(core, &single, &entry);
	if ((err == STD_E_OK) && (entry->window_steps > core->window_free)) {
		/* Its handler begins in this clock. */
		xtensa_window_overflow(core);
		core->reg.pc = core->next_pc;
		err = xtensa_fetch(core, &single, &entry);
	}
	if (err == STD_E_OK) {
		uint32 following = core->reg.pc + entry->instruction.length;
		std_bool loop_end = (following == core->reg.lend) && (core->reg.lcount != 0U)
			&& ((core->reg.ps & XTENSA_PS_EXCM) == 0U);

		/* At the end of a loop also a jump to the following instruction leaves it. */
		core->next_pc = loop_end ? NO_JUMP : following;
		err = (entry->execute != NULL) ? entry->execute(core, &entry->instruction)
			: xtensa_fault(core, "this simulator does not have the instruction yet", 0U);
		if (loop_end && (core->next_pc == NO_JUMP)) {
			core->reg.lcount--;
			core->next_pc = core->reg.lbeg;
		}
	}
	if (err == STD_E_OK) {
		core->instructions++;
	}
	else if (err == XTENSA_E_ORDER) {
		return err;
	}
	else if (err != XTENSA_E_EXCEPTION) {
		report_stop(core, entry);
		return err;
	}
#ifdef ATHRILL_ENABLE_JIT
	xtensa_jit_interpreted(core, err == STD_E_OK ? &entry->instruction : NULL);
#endif
	core->reg.pc = core->next_pc;
	cpu_core->elaps++;
	return STD_E_OK;
}

Std_ReturnType cpu_supply_clock_for(CpuType *cpu, CoreIdType id)
{
	CpuCoreType *cpu_core = &cpu->cores[id];
	TargetCoreType *core = &cpu_core->core;
	uint32 pc;
	Std_ReturnType err;

	if (core->event_test >= core->event_clock) {
		if (core->event_test == UINT64_MAX) {
			cpu_core->elaps++;
			return STD_E_OK;
		}
		xtensa_run_event(core);
	}
	pc = core->reg.pc;
	if (core->is_halt || ((pc == cpu->halt.idle_pc) && athrill_idle_spin_halt_before_execute(id))) {
		cpu_core->elaps++;
		return STD_E_OK;
	}
	err = execute_one(cpu_core);
	if ((err == STD_E_OK) && (core->reg.pc == pc)) {
		athrill_idle_spin_halt_after_execute(id, pc);
	}
	return err;
}

Std_ReturnType cpu_supply_clock(CoreIdType id)
{
	return cpu_supply_clock_for(&virtual_cpu, id);
}

void cpu_set_current_core(CoreIdType id)
{
	virtual_cpu.current_core = &virtual_cpu.cores[id];
}

std_bool cpu_is_halt(CoreIdType id)
{
	return virtual_cpu.cores[id].core.is_halt;
}

std_bool cpu_is_halt_all(void)
{
	int i;

	for (i = 0; i < cpu_config_get_core_id_num(); i++) {
		if (!cpu_is_halt((CoreIdType)i)) {
			return FALSE;
		}
	}
	return TRUE;
}

void cpu_mpu_construct_containers(CoreIdType id)
{
	(void)id;
}

void cpu_illegal_opcode_trap(CoreIdType id)
{
	(void)id;
}

/* FALSE: an error of cpu_supply_clock() ends the run. */
std_bool cpu_illegal_access(CoreIdType id)
{
	(void)id;
	return FALSE;
}

uint32 cpu_get_current_core_id(void)
{
	return (virtual_cpu.current_core != NULL) ? virtual_cpu.current_core->core.core_id : 0U;
}

uint32 cpu_get_ep(const TargetCoreType *core)
{
	(void)core;
	return 0U;
}

uint32 cpu_get_current_core_register(uint32 i)
{
	const TargetCoreType *core = &virtual_cpu.current_core->core;

	return core->reg.ar[xtensa_ar_index(core, i)];
}

AthrillAddrType cpu_get_current_core_pc(void)
{
	return virtual_cpu.current_core->core.reg.pc;
}

void cpu_set_core_pc(CoreIdType id, AthrillAddrType pc)
{
	virtual_cpu.cores[id].core.reg.pc = pc;
}

uint32 cpu_get_current_core_sp(void)
{
	return cpu_get_sp(&virtual_cpu.current_core->core);
}

uint32 cpu_get_current_core_ep(void)
{
	return 0U;
}

AthrillAddrType cpu_get_return_addr(const TargetCoreType *core)
{
	return core->reg.ar[xtensa_ar_index(core, CPU_REG_LP)];
}

CoreIdType cpu_get_core_id(const TargetCoreType *core)
{
	return core->core_id;
}
