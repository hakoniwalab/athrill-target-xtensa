#ifndef ATHRILL_XTENSA_JIT_EMIT_H
#define ATHRILL_XTENSA_JIT_EMIT_H

#include "xtensa_jit.h"
#include "xtensa_exec.h"
#include "athrill_jit.h"
#include <stddef.h>

typedef struct {
	uint64 budget;
	uint64 first_cycle;
	uint64 done;
	uint64 slot;
	uint64 indirect;
	uint64 blocks;
	uint64 native;
	uint64 by_id[XTENSA_INSTRUCTION_NUM];
	XtensaCpuClock *time;
	uint64 *clock;
	XtensaDeviceState *device;
	Std_ReturnType error;
	std_bool exception;
} XtensaJitCtx;

#define JIT_CTX(field) athrill_jit_ctx(offsetof(XtensaJitCtx, field), 8U)
#define JIT_REG(field) athrill_jit_core(offsetof(TargetCoreType, reg.field), 4U)
#define JIT_NEXT_PC athrill_jit_core(offsetof(TargetCoreType, next_pc), 4U)

typedef struct {
	AthrillJitBuilder *builder;
	const TargetCoreType *core;
	const XtensaInstruction *instruction;
	uint32 pc;
	uint32 following;
	uint32 key;
	std_bool marked;
	std_bool count_native;
	AthrillJitLabel *zero_divisor;
} XtensaJitEmit;

uint64 xtensa_jit_tag(uint32 pc, uint32 key);
std_bool xtensa_jit_loop(uint32 id);
std_bool xtensa_jit_branch(uint32 id);
std_bool xtensa_jit_ends(const XtensaInstruction *instruction);
std_bool xtensa_jit_native(const XtensaInstruction *instruction);
std_bool xtensa_jit_emit(XtensaJitEmit *emit);
void xtensa_jit_fallthrough(XtensaJitEmit *emit);
void xtensa_jit_direct(XtensaJitEmit *emit, uint32 pc);
void xtensa_jit_repeat(XtensaJitEmit *emit);

#endif
