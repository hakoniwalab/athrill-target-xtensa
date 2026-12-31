#ifndef ATHRILL_XTENSA_JIT_H
#define ATHRILL_XTENSA_JIT_H

#include "cpu.h"

#ifdef ATHRILL_ENABLE_JIT

#define XTENSA_JIT_TRANSLATE_AFTER 16U

void xtensa_jit_init(XtensaDeviceState *device);
void xtensa_jit_destroy(XtensaDeviceState *device);
void xtensa_jit_clear(XtensaDeviceState *device);
void xtensa_jit_written(XtensaDeviceState *device, const uint8 *memory, uint32 size);
void xtensa_jit_fill(const TargetCoreType *core, uint32 address, std_bool write);

/* A zero count with STD_E_OK asks the caller to interpret one instruction. */
Std_ReturnType xtensa_jit_run(CpuType *cpu, CoreIdType id, XtensaCpuClock *time,
	uint64 last, uint64 *clock, uint64 *done);
void xtensa_jit_interpreted(const TargetCoreType *core, const XtensaInstruction *instruction);

/* The differential test counts executions, including those reached by links. */
void xtensa_jit_count_native(XtensaDeviceState *device);
uint64 xtensa_jit_native_count(const XtensaDeviceState *device, uint32 id);

#endif
#endif
