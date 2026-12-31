#ifndef ATHRILL_XTENSA_TARGET_CPU_H
#define ATHRILL_XTENSA_TARGET_CPU_H

#include "std_types.h"
#include "std_errno.h"
#include "cpu_config.h"
#include "xtensa_decode.h"

#define ATHRILL_TARGET_ARCH "Xtensa LX7"
#define ATHRILL_TARGET_VERSION "0.2.0"
#define CPU_REG_SP 1U
#define CPU_REG_LP 0U

typedef enum { CpuMemoryAccess_NONE = 0, CpuMemoryAccess_READ, CpuMemoryAccess_WRITE, CpuMemoryAccess_EXEC } CpuMemoryAccessType;
typedef enum { OpCodeId_Illegal = 0, OpCodeId_Num } OpCodeId;
typedef struct { uint32 code; } OpDecodedCodeType;

#define XTENSA_AR_NUM 64U		/* the registers behind the window */
#define XTENSA_WINDOW_NUM 16U		/* a0 to a15 */
#define XTENSA_WINDOW_UNIT 4U		/* registers for each step of WINDOWBASE */
#define XTENSA_WINDOW_STEPS (XTENSA_AR_NUM / XTENSA_WINDOW_UNIT)

#define XTENSA_PS_INTLEVEL 0x0000000fU
#define XTENSA_PS_EXCM 0x00000010U
#define XTENSA_PS_UM 0x00000020U	/* which vector an exception takes */
#define XTENSA_PS_OWB 0x00000f00U	/* WINDOWBASE before a window exception */
#define XTENSA_PS_OWB_SHIFT 8U
#define XTENSA_PS_CALLINC 0x00030000U	/* how far the next ENTRY moves the window */
#define XTENSA_PS_CALLINC_SHIFT 16U
#define XTENSA_PS_WOE 0x00040000U	/* window exceptions are on */

#define XTENSA_LEVEL_NUM 8U		/* interrupt levels; index 0 is not used */
#define XTENSA_TIMER_NUM 3U

#define XTENSA_CPENABLE_FPU 0x1U		/* coprocessor 0 */
#define XTENSA_FR_NUM 16U
#define XTENSA_FCR_ROUNDING 0x3U	/* to nearest, to 0, up, down */

#define XTENSA_REGION_NUM 8U		/* of 512 MiB, each with its access rights */
#define XTENSA_REGION_SHIFT 29U
#define XTENSA_REGION_AFTER_RESET 2U	/* everything is allowed */

#define XTENSA_PAGE_SIZE 4096U
#define XTENSA_PAGE_MASK (XTENSA_PAGE_SIZE - 1U)
#define XTENSA_DECODE_DIRECTORY_SIZE 1024U

struct TargetCoreTypeTag;
typedef Std_ReturnType (*XtensaExecutor)(struct TargetCoreTypeTag *core, const XtensaInstruction *instruction);

typedef struct {
	XtensaExecutor execute;
	uint32 code;		/* what the memory had: compared at each use */
	uint32 mask;		/* the bits of its length */
	uint32 window_steps;	/* how far its highest register is in the window: 0 to 3 */
	uint32 checked;		/* bytes compared for a Bluetooth entry, or 0 */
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
	uint32 br;		/* the 16 booleans */
	uint32 scompare1;
	uint32 acc_low;		/* the 40 bits of MAC16's accumulator */
	uint32 acc_high;
	uint32 mr[4];
	uint32 epc[XTENSA_LEVEL_NUM];
	uint32 eps[XTENSA_LEVEL_NUM];
	uint32 excsave[XTENSA_LEVEL_NUM];
	uint32 depc;
	uint32 vecbase;
	uint32 exccause;
	uint32 excvaddr;
	uint32 interrupt;	/* a bit for each of the 32 interrupts, without those that follow their line */
	uint32 intenable;
	uint32 ccount_offset;	/* CCOUNT is TargetCoreType.clock plus this */
	uint32 ccompare[XTENSA_TIMER_NUM];
	uint32 cpenable;
	uint32 memctl;		/* what is written, without an effect, up to dbreaka */
	uint32 atomctl;
	uint32 ddr;
	uint32 icount;
	uint32 ibreaka[2];
	uint32 dbreaka[2];
	uint32 fetch_rights[XTENSA_REGION_NUM];	/* 4 bits, and data_rights: written and read, without an effect */
	uint32 data_rights[XTENSA_REGION_NUM];
	uint32 debugcause;
	uint32 misc[4];
	uint32 threadptr;
	uint32 fr[XTENSA_FR_NUM];	/* single precision, as bits */
	uint32 fcr;
	uint32 fsr;
} CpuRegisterType;

typedef struct TargetCoreTypeTag {
	CoreIdType core_id;
	CpuRegisterType reg;
	uint32 next_pc;		/* where execution goes on after this instruction */
	uint64 instructions;	/* since reset */
	std_bool is_halt;	/* until an interrupt; also while the core is stopped */
	std_bool is_stopped;	/* from outside the core */
	std_bool was_halt;	/* before it was stopped */
	std_bool stop_is_new;	/* it has had no turn since it was stopped from outside */
	const char *fault;	/* why the simulator stopped the core; NULL: running */
	uint32 fault_address;
	/* The rest follows from the state above and from memory: a snapshot leaves it out. */
	uint32 lines;		/* the levels of the interrupt lines, from the interrupt matrix */
	uint64 clock;		/* in cycles of the CPU: src/device/xtensa_cpu_clock.h */
	uint64 event_test;	/* clock, or UINT64_MAX: no cycle begins now, and the core waits */
	uint64 timer_clock[XTENSA_TIMER_NUM];	/* when CCOUNT is CCOMPARE the next time */
	uint64 event_clock;	/* no timer and no interrupt has to be looked at before */
	uint32 window_free;	/* steps of the window without registers of a caller: 0 to 3 */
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
