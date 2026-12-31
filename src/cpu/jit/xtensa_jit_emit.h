#ifndef ATHRILL_XTENSA_JIT_EMIT_H
#define ATHRILL_XTENSA_JIT_EMIT_H

#include "xtensa_jit.h"
#include "xtensa_exec.h"
#include "athrill_jit.h"
#include <stddef.h>

/* The key of a block: WINDOWBASE, PS.EXCM, and this one. Short blocks fill what is left of a budget, and lead to each other. */
#define XTENSA_JIT_SHORT 0x20U
#define XTENSA_JIT_PAGES 64U
#define XTENSA_JIT_ENTRY_SHIFT 4U

typedef struct {
	uint64 tag;
	uint64 bias;
} XtensaJitPage;

_Static_assert(sizeof(XtensaJitPage) == (1U << XTENSA_JIT_ENTRY_SHIFT), "JIT page entry size");

typedef struct {
	XtensaJitPage read[XTENSA_JIT_PAGES];
	XtensaJitPage write[XTENSA_JIT_PAGES];
	uint64 budget;
	uint64 first_cycle;
	uint64 done;
	uint64 slot;
	uint64 indirect;
	uint64 blocks;
	uint64 native;
	uint64 loads;
	uint64 stores;
	uint64 misses;
	uint64 by_id[XTENSA_INSTRUCTION_NUM];
	XtensaCpuClock *time;
	uint64 *clock;
	XtensaDeviceState *device;
	Std_ReturnType error;
	std_bool exception;
} XtensaJitCtx;

/* look_up uses the builder's first argument. Give it the shared context
 * there and pass the core of this turn as its second argument. */
#define JIT_CTX(field) athrill_jit_core(offsetof(XtensaJitCtx, field), 8U)
#define JIT_REG(field) athrill_jit_ctx(offsetof(TargetCoreType, reg.field), 4U)

typedef struct {
	AthrillJitBuilder *builder;
	const TargetCoreType *core;
	const XtensaInstruction *instruction;
	uint32 pc;
	uint32 following;
	uint32 key;
	std_bool first;
	std_bool marked;
	std_bool count_native;
	AthrillJitLabel *slow;
	AthrillJitLabel *miss;
} XtensaJitEmit;

uint64 xtensa_jit_tag(uint32 pc, uint32 key);
uint8 *xtensa_jit_host(CoreIdType id, uint32 address, uint32 size);
std_bool xtensa_jit_loop(uint32 id);
std_bool xtensa_jit_branch(uint32 id);
std_bool xtensa_jit_ends(const XtensaInstruction *instruction);
std_bool xtensa_jit_native(const XtensaInstruction *instruction);
std_bool xtensa_jit_memory(uint32 id);
std_bool xtensa_jit_emit(XtensaJitEmit *emit);
void xtensa_jit_fallthrough(XtensaJitEmit *emit);
void xtensa_jit_direct(XtensaJitEmit *emit, uint32 pc);
void xtensa_jit_repeat(XtensaJitEmit *emit);

#endif
