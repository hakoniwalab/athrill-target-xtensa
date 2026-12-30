#ifndef ATHRILL_XTENSA_TARGET_CPU_H
#define ATHRILL_XTENSA_TARGET_CPU_H

#include "std_types.h"
#include "std_errno.h"
#include "cpu_config.h"
#include "xtensa_decode.h"

#define ATHRILL_TARGET_ARCH "Xtensa LX7"
#define ATHRILL_TARGET_VERSION "0.1.0"
#define CPU_REG_SP 1U
#define CPU_REG_LP 0U

typedef enum { CpuMemoryAccess_NONE = 0, CpuMemoryAccess_READ, CpuMemoryAccess_WRITE, CpuMemoryAccess_EXEC } CpuMemoryAccessType;
typedef enum { OpCodeId_Illegal = 0, OpCodeId_Num } OpCodeId;
typedef struct { uint32 code; } OpDecodedCodeType;

#define XTENSA_AR_NUM 64U		/* the registers behind the window */
#define XTENSA_WINDOW_NUM 16U		/* a0 to a15 */
#define XTENSA_WINDOW_UNIT 4U		/* registers for each step of WINDOWBASE */

#define XTENSA_PAGE_SIZE 4096U
#define XTENSA_PAGE_MASK (XTENSA_PAGE_SIZE - 1U)
#define XTENSA_DECODE_DIRECTORY_SIZE 1024U

struct TargetCoreTypeTag;
typedef Std_ReturnType (*XtensaExecutor)(struct TargetCoreTypeTag *core, const XtensaInstruction *instruction);

typedef struct {
	XtensaExecutor execute;
	uint32 code;		/* what the memory had: compared at each use */
	uint32 mask;		/* the bits of its length */
	XtensaInstruction instruction;
} XtensaDecodedInstruction;

/* The decoded instructions of 4 KiB of code. An instruction may start at every byte. */
typedef struct {
	uint32 address;
	const uint8 *code;
	uint16 place[XTENSA_PAGE_SIZE];	/* in instructions[], plus 1; 0: not decoded yet */
	uint32 count;
	uint32 capacity;
	XtensaDecodedInstruction *instructions;
} XtensaDecodePage;

/* The ROM or RAM region found last */
typedef struct {
	std_bool valid;
	std_bool writable;
	uint32 start;
	uint32 size;
	uint8 *data;
} XtensaMemoryWindow;

/* What a program can see of the processor. A snapshot has to have all of it. */
typedef struct {
	uint32 ar[XTENSA_AR_NUM];
	uint32 pc;
	uint32 window_base;	/* 0 to 15 */
	uint32 window_start;	/* a bit for each step of WINDOWBASE */
	uint32 sar;
	uint32 lbeg;
	uint32 lend;
	uint32 lcount;
	uint32 ps;
} CpuRegisterType;

typedef struct TargetCoreTypeTag {
	CoreIdType core_id;
	CpuRegisterType reg;
	uint32 next_pc;		/* where execution goes on after this instruction */
	uint64 instructions;	/* since reset */
	std_bool is_halt;
	const char *fault;	/* why the simulator stopped the core; NULL: running */
	uint32 fault_address;
	/* The rest only makes the simulator faster: it can be thrown away at any time. */
	XtensaMemoryWindow memory_window;
	XtensaDecodePage *code_page;
	XtensaDecodePage *decode_pages[XTENSA_DECODE_DIRECTORY_SIZE];
} TargetCoreType;

/* Where a0 to a15 of the present window are in ar[] */
static inline uint32 xtensa_ar_index(const TargetCoreType *core, uint32 number)
{
	return ((core->reg.window_base * XTENSA_WINDOW_UNIT) + number) % XTENSA_AR_NUM;
}

static inline uint32 *xtensa_ar(TargetCoreType *core, sint32 number)
{
	return &core->reg.ar[xtensa_ar_index(core, (uint32)number)];
}

static inline AthrillAddrType cpu_get_pc(const TargetCoreType *core)
{
	return core->reg.pc;
}

static inline uint32 cpu_get_sp(const TargetCoreType *core)
{
	return core->reg.ar[xtensa_ar_index(core, CPU_REG_SP)];
}

#endif
