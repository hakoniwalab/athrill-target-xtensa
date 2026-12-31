/* Included by xtensa_batch.c alone. See athrill_poll_fast_forward.h for the rule. */
#ifndef ATHRILL_XTENSA_POLL_FAST_FORWARD_H
#define ATHRILL_XTENSA_POLL_FAST_FORWARD_H

#include "mpu_ops.h"
#include <string.h>

#define POLL_TURN_MAX_LENGTH 32U

/* Only the address registers and the pc. L32AI uses the L32I executor here. */
static std_bool poll_instruction(XtensaInstructionId id)
{
	switch (id) {
	case XTENSA_L8UI:
	case XTENSA_L16UI:
	case XTENSA_L16SI:
	case XTENSA_L32I:
	case XTENSA_L32I_N:
	case XTENSA_L32AI:
	case XTENSA_L32R:
	case XTENSA_ABS:
	case XTENSA_ADD:
	case XTENSA_ADD_N:
	case XTENSA_ADDI:
	case XTENSA_ADDI_N:
	case XTENSA_ADDMI:
	case XTENSA_ADDX2:
	case XTENSA_ADDX4:
	case XTENSA_ADDX8:
	case XTENSA_AND:
	case XTENSA_CLAMPS:
	case XTENSA_EXTUI:
	case XTENSA_MAX:
	case XTENSA_MAXU:
	case XTENSA_MIN:
	case XTENSA_MINU:
	case XTENSA_MOV_N:
	case XTENSA_MOVEQZ:
	case XTENSA_MOVGEZ:
	case XTENSA_MOVI:
	case XTENSA_MOVI_N:
	case XTENSA_MOVLTZ:
	case XTENSA_MOVNEZ:
	case XTENSA_MUL16S:
	case XTENSA_MUL16U:
	case XTENSA_MULL:
	case XTENSA_MULSH:
	case XTENSA_MULUH:
	case XTENSA_NEG:
	case XTENSA_NSA:
	case XTENSA_NSAU:
	case XTENSA_OR:
	case XTENSA_QUOS:
	case XTENSA_QUOU:
	case XTENSA_REMS:
	case XTENSA_REMU:
	case XTENSA_SALT:
	case XTENSA_SALTU:
	case XTENSA_SEXT:
	case XTENSA_SLL:
	case XTENSA_SLLI:
	case XTENSA_SRA:
	case XTENSA_SRAI:
	case XTENSA_SRC:
	case XTENSA_SRL:
	case XTENSA_SRLI:
	case XTENSA_SUB:
	case XTENSA_SUBX2:
	case XTENSA_SUBX4:
	case XTENSA_SUBX8:
	case XTENSA_XOR:
	case XTENSA_BALL:
	case XTENSA_BANY:
	case XTENSA_BBC:
	case XTENSA_BBCI:
	case XTENSA_BBS:
	case XTENSA_BBSI:
	case XTENSA_BEQ:
	case XTENSA_BEQI:
	case XTENSA_BEQZ:
	case XTENSA_BEQZ_N:
	case XTENSA_BGE:
	case XTENSA_BGEI:
	case XTENSA_BGEU:
	case XTENSA_BGEUI:
	case XTENSA_BGEZ:
	case XTENSA_BLT:
	case XTENSA_BLTI:
	case XTENSA_BLTU:
	case XTENSA_BLTUI:
	case XTENSA_BLTZ:
	case XTENSA_BNALL:
	case XTENSA_BNE:
	case XTENSA_BNEI:
	case XTENSA_BNEZ:
	case XTENSA_BNEZ_N:
	case XTENSA_BNONE:
	case XTENSA_J:
	case XTENSA_NOP:
	case XTENSA_NOP_N:
	case XTENSA_MEMW:
	case XTENSA_EXTW:
		return TRUE;
	default:
		return FALSE;
	}
}

static std_bool poll_can_step(const CpuType *cpu, TargetCoreType *core)
{
	XtensaDecodedInstruction single;
	const XtensaDecodedInstruction *entry;
	uint32 pc = core->reg.pc;
	uint8 *code;

	/* Leave a possible fetch exception to the instruction that takes it. */
	if (pc == cpu->halt.idle_pc || mpu_get_host_memory(core->core_id, pc, 3U, FALSE, &code) != STD_E_OK
		|| xtensa_fetch(core, &single, &entry) != STD_E_OK) {
		return FALSE;
	}
	return entry->window_steps <= core->window_free && poll_instruction(entry->instruction.id)
		&& (core->reg.lcount == 0U || pc + entry->instruction.length != core->reg.lend);
}

/* From the last cycle executed to the last one counted, keeping the fraction of a cycle. */
static void poll_advance(TargetCoreType *core, XtensaCpuClock *time, uint64 cycles, uint64 *clock)
{
	uint64 clocks = time->period == 0U ? cycles : xtensa_cpu_clock_until(time, cycles);

	(void)xtensa_cpu_clock_advance(time, time->clock + clocks);
	*clock = time->clock;
	core->clock = time->cycles;
	core->event_test = time->cycles;
}

/* Start just after the stable read. Every instruction of the first turn really runs. */
static Std_ReturnType poll_fast_forward(CpuType *cpu, CoreIdType id, XtensaCpuClock *time, uint64 last, uint64 *clock)
{
	XtensaDeviceState *device = &cpu->target_state.device;
	CpuCoreType *cpu_core = &cpu->cores[id];
	TargetCoreType *core = &cpu_core->core;
	CpuRegisterType before = core->reg;
	uint64 turn = 0U;
	uint64 rest;
	uint64 skipped;

	device->poll_stop = FALSE;
	if (device->order_limit < last) {
		last = device->order_limit;
	}
	if (last <= *clock || core->event_clock <= core->clock) {
		return STD_E_OK;
	}
	rest = xtensa_cpu_clock_cycles(time, last) - time->cycles;
	if (rest >= core->event_clock - core->clock) {
		rest = core->event_clock - core->clock - 1U;
	}
	do {
		uint64 instructions = core->instructions;
		Std_ReturnType err;

		if (turn == rest || turn == POLL_TURN_MAX_LENGTH || !poll_can_step(cpu, core)) {
			return STD_E_OK;
		}
		poll_advance(core, time, 1U, clock);
		device->live_read = FALSE;
		err = cpu_supply_clock_for(cpu, id);
		device->poll_stop = FALSE;
		if (err != STD_E_OK || device->tick_now || device->live_read || core->is_halt
			|| core->instructions == instructions || core->event_clock <= core->clock) {
			return err;
		}
		turn++;
	} while (core->reg.pc != before.pc);
	if (memcmp(&before, &core->reg, sizeof(before)) != 0) {
		return STD_E_OK;
	}
	skipped = athrill_poll_fast_forward_clocks(&cpu->poll_fast_forward, turn, rest - turn);
	if (skipped != 0U) {
		uint64 start = *clock;

		poll_advance(core, time, skipped, clock);
		core->instructions += skipped;
		cpu_core->elaps += skipped;
		/* The helper counted cycles. The report is in clocks of the machine. */
		cpu->poll_fast_forward.clocks += (*clock - start) - skipped;
	}
	return STD_E_OK;
}

#endif
