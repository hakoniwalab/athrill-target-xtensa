/* Run the same batch twice. The memory map has two views of the same RAM. */
#include "xtensa_jit_emit.h"
#include "cpuemu_ops.h"
#include "std_cpu_ops.h"
#include "mpu.h"
#include "mpu_ops.h"
#include <stdlib.h>
#include <string.h>

#define BASE 0x40378000U
#define ALIAS 0x3fc88000U
#define MMIO 0x60000000U
#define SIZE (2U * XTENSA_PAGE_SIZE)
#define START (BASE + 0x401U)
#define SPIN 0xffff06U
#define NOP 0xf03dU

static uint8 storage[SIZE + 1U];
static uint8 *const ram = storage + 1U;
static MpuAddressRegionType regions[] = {
	{ .type = GLOBAL_MEMORY, .start = BASE, .size = SIZE, .data = storage + 1U },
	{ .type = GLOBAL_MEMORY, .start = ALIAS, .size = SIZE, .data = storage + 1U },
};

#ifdef ATHRILL_ENABLE_MULTI_INSTANCE
static CpuType cpu;
static MpuAddressMapType map;

CpuType *athrill_current_cpu(void)
{
	return &cpu;
}

MpuAddressMapType *athrill_current_mpu(void)
{
	return &map;
}

void *athrill_current_thread_machine(void)
{
	return NULL;
}

int athrill_machine_is_process(void *machine)
{
	(void)machine;
	return 1;
}

FILE *athrill_machine_diagnostics(void *machine)
{
	(void)machine;
	return stdout;
}
#else
MpuAddressMapType mpu_address_map;
#endif

static uint64 clock_now;
static uint32 seed = 0x849e17a3U;
static uint32 cases;
static uint32 after;
static uint64 device_clock;
static uint32 device_value;

static uint32 random_word(void)
{
	seed ^= seed << 13;
	seed ^= seed >> 17;
	seed ^= seed << 5;
	return seed;
}

static void check(std_bool ok, const char *what)
{
	if (!ok) {
		fprintf(stderr, "case %u, seed %08x: %s\n", cases, seed, what);
		exit(1);
	}
}

int cpu_config_get_core_id_num(void)
{
	return CPU_CONFIG_CORE_NUM;
}

uint64 cpuemu_get_clock(void)
{
	return clock_now;
}

Std_ReturnType cpuemu_get_devcfg_value(const char *key, uint32 *value)
{
	if (strcmp(key, "DEVICE_CONFIG_XTENSA_JIT") == 0) {
		*value = 1U;
		return STD_E_OK;
	}
	if (strcmp(key, "DEVICE_CONFIG_XTENSA_JIT_AFTER") == 0) {
		*value = after;
		return STD_E_OK;
	}
	return STD_E_NOENT;
}

void athrill_idle_spin_halt_register_target(const AthrillIdleSpinHaltTargetOps *ops)
{
	virtual_cpu.halt.ops = ops;
}

std_bool athrill_idle_spin_halt_before_execute(CoreIdType id)
{
	virtual_cpu.cores[id].core.is_halt = TRUE;
	return TRUE;
}

void athrill_idle_spin_halt_after_execute(CoreIdType id, AthrillAddrType pc)
{
	const AthrillIdleSpinHaltTargetOps *ops = virtual_cpu.halt.ops;

	if (ops->halt_ready(id) && ops->is_branch_to_self(id, pc)) {
		virtual_cpu.cores[id].core.is_halt = TRUE;
	}
}

Std_ReturnType mpu_get_memory_window(CoreIdType id, AthrillAddrType addr, AthrillAddrType *start,
	AthrillAddrType *size, uint8 **data, std_bool *writable)
{
	(void)id;
	*start = addr - ALIAS < SIZE ? ALIAS : BASE;
	*size = SIZE;
	*data = ram;
	*writable = TRUE;
	return addr - *start < SIZE ? STD_E_OK : STD_E_NOENT;
}

Std_ReturnType mpu_get_host_memory(CoreIdType id, AthrillAddrType addr, AthrillAddrType size,
	std_bool write, uint8 **data)
{
	uint32 start = addr - ALIAS < SIZE ? ALIAS : BASE;

	(void)id;
	(void)write;
	if (addr - start >= SIZE || size > SIZE - (addr - start)) {
		return STD_E_NOENT;
	}
	*data = ram + (addr - start);
	return STD_E_OK;
}

static Std_ReturnType mmio(uint32 address, uint32 value)
{
	if (address != MMIO) {
		return STD_E_SEGV;
	}
	device_value = value;
	device_clock = cpuemu_get_clock();
	virtual_cpu.target_state.device.tick_now = TRUE;
	return STD_E_OK;
}

#define BUS(bits, type) \
Std_ReturnType mpu_put_data##bits(CoreIdType id, AthrillAddrType addr, type value) \
{ \
	(void)id; \
	return mmio(addr, value); \
} \
Std_ReturnType mpu_get_data##bits(CoreIdType id, AthrillAddrType addr, type *value) \
{ \
	(void)id; \
	*value = (type)cpuemu_get_clock(); \
	return mmio(addr, *value); \
}

BUS(8, uint8)
BUS(16, uint16)
BUS(32, uint32)

static uint32 put(uint32 pc, uint32 word)
{
	uint32 length = xtensa_instruction_length((uint8)word);

	check(pc - BASE <= SIZE - length, "program outside memory");
	if (memcmp(ram + (pc - BASE), &word, length) != 0) {
		check(esp32s3_device_write(pc, &word, length), "write program");
	}
	return pc + length;
}

/* Random words constrained by the decoder's fixed bits, including the rare
 * instructions that have only one encoding. Always check the decoded id.
 */
static uint32 word_for(uint32 id, uint32 pc, XtensaInstruction *insn)
{
	const XtensaInstructionInfo *info = &xtensa_instructions[id];
	uint32 attempt;

	for (attempt = 0U; attempt < 10000U; attempt++) {
		uint32 word = (random_word() & ~info->mask) | info->match;

		if (xtensa_decode(word, pc, insn) && insn->id == id && xtensa_jit_native(insn)) {
			return word;
		}
	}
	fprintf(stderr, "no word for %s\n", info->name);
	exit(1);
}

static void initial(TargetCoreType *core, uint32 pc, uint32 n)
{
	static const uint32 values[] = { 0U, 1U, UINT32_MAX, 0x80000000U, 0x7fffffffU, 32U };
	uint32 i;

	xtensa_reset(core, 0U);
	core->reg.pc = pc;
	core->reg.window_base = n % XTENSA_WINDOW_STEPS;
	core->reg.window_start = 1U << core->reg.window_base;
	core->reg.ps = (n & 16U) ? XTENSA_PS_EXCM : 0U;
	core->reg.sar = n % 4U == 0U ? 0U : n % 4U == 1U ? 32U : random_word() & 63U;
	core->reg.ccount_offset = random_word();
	core->reg.vecbase = BASE;
	core->instructions = random_word();
	core->reg.lcount = n % 6U;
	core->reg.lbeg = pc;
	core->reg.lend = BASE + 0x800U;
	for (i = 0U; i < XTENSA_AR_NUM; i++) {
		core->reg.ar[i] = (n & 1U) ? random_word() : values[(i + n / 2U) % 6U];
	}
	xtensa_update_window(core);
	xtensa_update_timers(core);
}

typedef struct {
	CpuRegisterType reg;
	uint8 memory[SIZE];
	uint64 clock;
	uint64 cycles;
	uint64 instructions;
	uint64 elaps;
	uint64 event_test;
	uint64 event_clock;
	uint64 executed;
	uint64 mmio_clock;
	uint32 mmio_value;
	uint32 next_pc;
	uint32 window_free;
	std_bool halt;
	std_bool stopped;
	std_bool was_halt;
	std_bool stop_is_new;
	std_bool tick;
	CpuBatchEndType end;
	Std_ReturnType error;
} Result;

static void run(Result *result, CoreIdType id, uint64 budget, uint64 limit)
{
	CpuCoreType *cpu_core = &virtual_cpu.cores[id];
	TargetCoreType *core = &cpu_core->core;

	clock_now = 0U;
	device_clock = 0U;
	device_value = 0U;
	cpu_core->elaps = 0U;
	virtual_cpu.target_state.device.tick_now = FALSE;
	result->error = cpu_supply_clocks_in_order(id, budget, limit, &clock_now, &result->executed, &result->end);
	result->reg = core->reg;
	memcpy(result->memory, ram, SIZE);
	result->clock = clock_now;
	result->cycles = core->clock;
	result->instructions = core->instructions;
	result->elaps = cpu_core->elaps;
	result->event_test = core->event_test;
	result->event_clock = core->event_clock;
	result->mmio_clock = device_clock;
	result->mmio_value = device_value;
	result->next_pc = core->next_pc;
	result->window_free = core->window_free;
	result->halt = core->is_halt;
	result->stopped = core->is_stopped;
	result->was_halt = core->was_halt;
	result->stop_is_new = core->stop_is_new;
	result->tick = virtual_cpu.target_state.device.tick_now;
}

static void compare(TargetCoreType *core, uint32 budget, uint64 limit)
{
	static TargetCoreType before;
	static uint8 program[SIZE];
	static Result expected, actual;
	XtensaDeviceState *device = &virtual_cpu.target_state.device;
	struct XtensaJitState *jit = device->jit;
	CoreIdType id = core->core_id;

	cases++;
	xtensa_forget_code(core);
	before = *core;
	memcpy(program, ram, SIZE);
	device->jit = NULL;
	run(&expected, id, budget, limit);
	xtensa_forget_code(core);
	*core = before;
	device->jit = jit;
	if (memcmp(program, ram, SIZE) != 0) {
		check(esp32s3_device_write(ALIAS, program, SIZE), "restore RAM");
	}
	run(&actual, id, budget, limit);
	if (memcmp(&expected, &actual, sizeof(actual)) != 0) {
		XtensaInstruction instruction;
		uint32 word;

		memcpy(&word, program + (before.reg.pc - BASE), sizeof(word));
		xtensa_decode(word, before.reg.pc, &instruction);
		fprintf(stderr, "pc %08x word %06x id %u window %u budget %u\n", before.reg.pc, word & 0xffffffU,
			instruction.id, before.reg.window_base, budget);
		fprintf(stderr, "expected pc %08x clock %llu count %llu, got %08x %llu %llu\n",
			expected.reg.pc, expected.clock, expected.instructions, actual.reg.pc, actual.clock, actual.instructions);
		for (uint32 i = 0U; i < XTENSA_AR_NUM; i++) {
			if (expected.reg.ar[i] != actual.reg.ar[i]) {
				fprintf(stderr, "ar[%u] %08x != %08x\n", i, expected.reg.ar[i], actual.reg.ar[i]);
			}
		}
		check(FALSE, "batch differs");
	}
}

static void single_instructions(void)
{
	uint32 id;

	for (id = 0U; id < XTENSA_INSTRUCTION_NUM; id++) {
		XtensaInstruction insn = { .id = id, .operand = { 0, XTENSA_SR_SAR } };
		uint32 n;

		if (!xtensa_jit_native(&insn)) {
			continue;
		}
		for (n = 0U; n < (id == XTENSA_RSR ? 512U : 256U); n++) {
			TargetCoreType *core = &virtual_cpu.cores[n & 1U].core;
			uint32 pc = START + (xtensa_jit_loop(id) ? 0U : n & 1U);
			uint32 word = word_for(id, pc, &insn);

			if (id == XTENSA_RSR && (insn.operand[1] == XTENSA_SR_CCOUNT) != (n >= 256U)) {
				n--;
				continue;
			}
			if (id == XTENSA_J && (uint32)insn.operand[0] == pc) {
				n--;
				continue;
			}
			put(put(pc, word), SPIN);
			initial(core, pc, n);
			if (id == XTENSA_QUOS || id == XTENSA_REMS || id == XTENSA_QUOU || id == XTENSA_REMU) {
				uint32 *divisor = xtensa_ar(core, insn.operand[2]);

				if (n % 8U == 0U) {
					*divisor = 0U;
				}
				else if (n % 8U == 1U) {
					*xtensa_ar(core, insn.operand[1]) = 0x80000000U;
					*divisor = UINT32_MAX;
				}
				else if (*divisor == 0U) {
					*divisor = 1U;
				}
			}
			compare(core, 1U, UINT64_MAX);
		}
		uint64 count = xtensa_jit_native_count(&virtual_cpu.target_state.device, id);

		printf("%-12s %llu\n", xtensa_instructions[id].name, count);
		check(count >= 200U, "too few native executions");
	}
}

static void random_programs(void)
{
	uint32 ids[XTENSA_INSTRUCTION_NUM];
	uint32 count = 0U;
	uint32 n;

	for (n = 0U; n < XTENSA_INSTRUCTION_NUM; n++) {
		XtensaInstruction insn = { .id = n, .operand = { 0, XTENSA_SR_SAR } };
		const XtensaInstructionInfo *info = &xtensa_instructions[n];

		if (xtensa_jit_native(&insn) && !xtensa_jit_ends(&insn)
			&& (info->operand_count == 0U ||
				xtensa_operand_layouts[info->first_operand + info->operand_count - 1U].kind != XTENSA_OPERAND_BRTARGET)) {
			ids[count++] = n;
		}
	}
	for (n = 0U; n < 512U; n++) {
		TargetCoreType *core = &virtual_cpu.cores[n & 1U].core;
		uint32 pc = START;
		uint32 i;

		initial(core, pc, n);
		put(BASE + 0x300U, SPIN);
		put(BASE + 0x3c0U, SPIN);
		for (i = 0U; i < 100U; i++) {
			XtensaInstruction insn;
			uint32 id = ids[random_word() % count];
			uint32 word = word_for(id, pc, &insn);

			pc = put(pc, word);
		}
		put(pc, SPIN);
		if (n % 4U == 0U) {
			core->reg.ps |= XTENSA_PS_WOE;
			core->reg.window_start |= 1U << ((core->reg.window_base + 1U) % 16U);
			xtensa_update_window(core);
			put(BASE, SPIN);
			put(BASE + 0x80U, SPIN);
			put(BASE + 0x100U, SPIN);
		}
		compare(core, 1U + n % 100U, UINT64_MAX);
	}
}

static void loops(void)
{
	TargetCoreType *core = &virtual_cpu.cores[0].core;
	uint32 length;

	for (length = 1U; length <= 64U; length++) {
		uint32 pc = START;
		uint32 i;

		for (i = 0U; i < length - 1U; i++) {
			pc = put(pc, NOP);
		}
		for (i = 0U; i < 6U; i++) {
			/* Fall through, taken to the next address, taken past it, or a call. */
			static const uint32 tails[] = { 0x20f0U, 0xfff016U, 0x003016U, 0xc0U };
			uint32 tail;

			for (tail = 0U; tail < 4U; tail++) {
				uint32 end = put(pc, tails[tail]);

				put(end, SPIN);
				put(end + 4U, SPIN);
				initial(core, START, i);
				core->reg.ps = (length + i) & 1U ? 0U : XTENSA_PS_EXCM;
				core->reg.lend = end;
				core->reg.lcount = i;
				*xtensa_ar(core, 0) = tail == 3U ? end + 4U : i & 1U;
				compare(core, 100U, UINT64_MAX);
			}
		}
	}
}

static void boundaries(void)
{
	TargetCoreType *core = &virtual_cpu.cores[0].core;
	XtensaDeviceState *device = &virtual_cpu.target_state.device;
	uint32 pc;
	uint32 i;

	/* First translate past the future ends, then discover them from the inside out. */
	xtensa_jit_clear(device);
	for (i = 0U; i < 20U; i++) {
		put(START + i * 2U, NOP);
	}
	put(START + 40U, SPIN);
	for (i = 0U; i < 10U; i++) {
		initial(core, START, 0U);
		core->reg.lend = START + 40U - 2U * i;
		core->reg.lcount = 2U;
		compare(core, 80U, UINT64_MAX);
		core = &virtual_cpu.cores[1].core;
		initial(core, START, 0U);
		core->reg.lend = START + 40U - 2U * i;
		core->reg.lbeg = START + 4U;
		core->reg.lcount = 3U;
		compare(core, 80U, UINT64_MAX);
		core = &virtual_cpu.cores[0].core;
	}
	/* A LOOP at an old end, then a new end in the same page. */
	pc = put(START, 0x038076U);
	pc = put(pc, NOP);
	pc = put(pc, NOP);
	put(pc, SPIN);
	initial(core, START, 0U);
	core->reg.lend = START + 3U;
	core->reg.lcount = 2U;
	*xtensa_ar(core, 0) = 3U;
	compare(core, 30U, UINT64_MAX);

	pc = BASE + XTENSA_PAGE_SIZE - 5U;
	put(put(put(pc, NOP), 0x20f0U), SPIN);
	initial(core, pc, 0U);
	compare(core, 10U, UINT64_MAX);

	pc = put(START, NOP);
	put(put(pc, NOP), SPIN);
	virtual_cpu.halt.idle_pc = pc;
	initial(core, START, 0U);
	compare(core, 10U, UINT64_MAX);
	virtual_cpu.halt.idle_pc = 0U;

	/* The timer interrupts halfway through a sequence. */
	put(BASE + 0x300U, SPIN);
	xtensa_jit_clear(device);
	for (i = 0U; i < 20U; i++) {
		put(START + 2U * i, NOP);
	}
	put(START + 40U, SPIN);
	initial(core, START, 0U);
	compare(core, 30U, UINT64_MAX);
	initial(core, START, 0U);
	core->reg.ccount_offset = 0U;
	core->reg.ccompare[0] = 10U;
	core->reg.intenable = 1U << 6;
	xtensa_update_timers(core);
	compare(core, 20U, UINT64_MAX);

	/* At the slower rate the device sees the clock of the access itself. */
	xtensa_cpu_clock_set(&device->cpu_clock, 0U, 2U, 5U);
	pc = put(START, 0x03ea20U);
	pc = put(pc, NOP);
	pc = put(pc, 0x006102U);
	put(pc, SPIN);
	for (i = 0U; i < 2U; i++) {
		initial(core, START, 0U);
		*xtensa_ar(core, 1) = MMIO;
		compare(core, 100U, i == 0U ? 6U : 100U);
	}
	memset(&device->cpu_clock, 0, sizeof(device->cpu_clock));
}

static void links(void)
{
	XtensaDeviceState *device = &virtual_cpu.target_state.device;
	TargetCoreType *core = &virtual_cpu.cores[0].core;
	uint32 pc;
	uint32 n;

	/* An odd pc, a direct exit then an indirect one back to the start. */
	xtensa_jit_clear(device);
	pc = put(START, 0x01c222U);
	pc = put(pc, 0x000046U);
	put(pc + 2U, 0x0003a0U);
	for (n = 0U; n < 32U; n++) {
		core = &virtual_cpu.cores[n % 2U].core;
		initial(core, START, n);
		*xtensa_ar(core, 3) = START;
		compare(core, 100U, UINT64_MAX);
	}
	/* Enter through an old link with a smaller budget or a narrower window. */
	initial(core, START, 31U);
	*xtensa_ar(core, 3) = START;
	compare(core, 4U, UINT64_MAX);
	initial(core, START, 15U);
	*xtensa_ar(core, 3) = START;
	put(START, 0x01c2f2U);
	compare(core, 100U, UINT64_MAX);
	initial(core, START, 15U);
	core->reg.ps = XTENSA_PS_WOE;
	core->reg.window_start |= 1U;
	xtensa_update_window(core);
	*xtensa_ar(core, 3) = START;
	put(BASE + 0x100U, SPIN);
	compare(core, 100U, UINT64_MAX);

	/* A device writes through the other view of the code while links exist. */
	uint32 word = 0x02c222U;

	check(esp32s3_device_write(ALIAS + START - BASE, &word, 3U), "alias write");
	initial(core, START, 0U);
	*xtensa_ar(core, 3) = START;
	compare(core, 100U, UINT64_MAX);
}

static void writes(void)
{
	TargetCoreType *core = &virtual_cpu.cores[0].core;
	uint32 pc = put(START, 0x006102U);

	put(put(pc, 0x20f0U), SPIN);
	initial(core, START, 0U);
	*xtensa_ar(core, 1) = ALIAS + pc - BASE;
	*xtensa_ar(core, 0) = 0x0601c222U;
	compare(core, 10U, UINT64_MAX);

	/* A store outside the instructions leaves their links usable. */
	pc = put(START, 0x006102U);
	pc = put(pc, 0x01c222U);
	put(pc, 0x0003a0U);
	initial(core, START, 0U);
	*xtensa_ar(core, 1) = ALIAS + 0x900U;
	*xtensa_ar(core, 3) = START;
	compare(core, 100U, UINT64_MAX);
}

static void mixed(void)
{
	TargetCoreType *core = &virtual_cpu.cores[0].core;
	uint32 pc = put(START, 0x061076U);
	uint32 i;

	/* A boolean branch can fall through to a load at the end of a loop. */
	pc = put(pc, 0x002122U);
	put(pc, SPIN);
	put(START + 10U, SPIN);
	for (i = 0U; i < 2U; i++) {
		initial(core, START, 0U);
		core->reg.br = i;
		core->reg.lend = pc;
		core->reg.lcount = 4U;
		*xtensa_ar(core, 1) = ALIAS + 0x900U;
		compare(core, 30U, UINT64_MAX);
	}
	/* A C fault after a native instruction reports the faulting pc. */
	pc = put(START, NOP);
	put(pc, 0x03ff20U);
	initial(core, START, 0U);
	compare(core, 10U, UINT64_MAX);
}

static void warmup(void)
{
	XtensaDeviceState *device = &virtual_cpu.target_state.device;
	TargetCoreType *core = &virtual_cpu.cores[0].core;
	uint32 pc = put(START, NOP);
	uint32 n;

	put(pc, 0x0003a0U);
	xtensa_jit_destroy(device);
	after = XTENSA_JIT_TRANSLATE_AFTER;
	xtensa_jit_init(device);
	xtensa_jit_count_native(device);
	for (n = 1U; n <= after; n++) {
		initial(core, START, 0U);
		*xtensa_ar(core, 3) = START;
		compare(core, 2U, UINT64_MAX);
		check(xtensa_jit_native_count(device, XTENSA_NOP_N) == (n == after), "translation threshold");
	}
}

int main(void)
{
	XtensaDeviceState *device = &virtual_cpu.target_state.device;

	mpu_address_map.dynamic_map = regions;
	mpu_address_map.dynamic_map_num = 2U;
	virtual_cpu.core_id_num = CPU_CONFIG_CORE_NUM;
	cpu_init();
	virtual_cpu.halt.spin_halt = TRUE;
	xtensa_jit_init(device);
	check(device->jit != NULL, "JIT unavailable");
	xtensa_jit_count_native(device);
	single_instructions();
	random_programs();
	loops();
	boundaries();
	links();
	writes();
	mixed();
	warmup();
	printf("%u batches matched\n", cases);
	xtensa_cpu_destroy();
	return 0;
}
