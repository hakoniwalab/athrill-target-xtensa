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
#define RAISING (MMIO + 0x10U)	/* a read raises interrupt line 0, and does not end the batch */
#define ROM 0x40000000U
#define OVERLAP 0x50000000U
#define SIZE (3U * XTENSA_PAGE_SIZE)
#define DATA (BASE + XTENSA_PAGE_SIZE)
#define START (BASE + 0x401U)
#define SPIN 0xffff06U
#define NOP 0xf03dU

static uint8 storage[SIZE + 1U];
static uint8 rom[XTENSA_PAGE_SIZE];
static uint8 *const ram = storage + 1U;
static MpuAddressRegionType regions[] = {
	{ .type = GLOBAL_MEMORY, .start = BASE, .size = SIZE, .data = storage + 1U },
	{ .type = GLOBAL_MEMORY, .start = ALIAS, .size = SIZE, .data = storage + 1U },
	{ .type = READONLY_MEMORY, .start = ROM, .size = sizeof(rom), .data = rom },
	{ .type = GLOBAL_MEMORY, .start = OVERLAP, .size = XTENSA_PAGE_SIZE, .data = storage + XTENSA_PAGE_SIZE - 3U },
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
	uint32 i;

	(void)id;
	for (i = 0U; i < sizeof(regions) / sizeof(regions[0]); i++) {
		const MpuAddressRegionType *region = &regions[i];

		if (addr - region->start < region->size) {
			*start = region->start;
			*size = region->size;
			*data = region->data;
			*writable = region->type == GLOBAL_MEMORY;
			return STD_E_OK;
		}
	}
	return STD_E_NOENT;
}

Std_ReturnType mpu_get_host_memory(CoreIdType id, AthrillAddrType addr, AthrillAddrType size,
	std_bool write, uint8 **data)
{
	AthrillAddrType start, length;
	std_bool writable;

	if (mpu_get_memory_window(id, addr, &start, &length, data, &writable) != STD_E_OK
		|| (write && !writable) || size > length - (addr - start)) {
		return STD_E_NOENT;
	}
	*data += addr - start;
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
	*value = (type)cpuemu_get_clock(); \
	if (addr == RAISING) { \
		xtensa_set_lines(&virtual_cpu.cores[id].core, 1U); \
		return STD_E_OK; \
	} \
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

		if (id == XTENSA_L32R) {
			/* Keep the literal in the first page, behind the instruction. */
			word |= 0xff0000U;
		}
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
	uint32 fault_address;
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

	clock_now = core->clock;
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
	result->fault_address = core->fault_address;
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
	/* Undo the interpreter's writes before the JIT sees the machine.
	 * Keep the old blocks so the guest store itself must invalidate them. */
	memcpy(ram, program, SIZE);
	device->jit = jit;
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

static void set_address(TargetCoreType *core, const XtensaInstruction *insn, uint32 address)
{
	uint32 id = insn->id;
	uint32 *base = xtensa_ar(core, insn->operand[1]);
	uint32 offset = insn->operand[2];

	core->reg.cpenable = XTENSA_CPENABLE_FPU;
	if (id == XTENSA_LSIP || id == XTENSA_SSIP || id == XTENSA_LSXP || id == XTENSA_SSXP) {
		offset = 0U;
	}
	else if (id == XTENSA_LSX || id == XTENSA_SSX) {
		uint32 *index = xtensa_ar(core, insn->operand[2]);

		if (index == base) {
			*base = address / 2U;
			return;
		}
		offset = *index;
	}
	*base = address - offset;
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
			if (id == XTENSA_ENTRY && (uint32)insn.operand[0] >= XTENSA_WINDOW_UNIT) {
				n--;
				continue;
			}
			put(put(pc, word), SPIN);
			initial(core, pc, n);
			if (id == XTENSA_ENTRY || id == XTENSA_RETW || id == XTENSA_RETW_N) {
				uint32 steps = 1U + n % 3U;
				uint32 caller = (core->reg.window_base + XTENSA_WINDOW_STEPS - steps) % XTENSA_WINDOW_STEPS;

				core->reg.ps = XTENSA_PS_WOE | (steps << XTENSA_PS_CALLINC_SHIFT);
				core->reg.window_start |= 1U << caller;
				*xtensa_ar(core, 0) = (steps << 30) | (random_word() & 0x3fffffffU);
				xtensa_update_window(core);
			}
			if (xtensa_jit_memory(id) && id != XTENSA_L32R) {
				if (xtensa_operand_layouts[xtensa_instructions[id].first_operand].kind == XTENSA_OPERAND_FPR) {
					core->reg.fr[insn.operand[0]] = random_word();
				}
				set_address(core, &insn, DATA + 0x400U + n);
			}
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

		if (xtensa_jit_native(&insn) && !xtensa_jit_ends(&insn) && !xtensa_jit_memory(n)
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

static void check_window(TargetCoreType *core, uint32 id, std_bool native)
{
	XtensaDeviceState *device = &virtual_cpu.target_state.device;
	uint64 count = xtensa_jit_native_count(device, id);

	xtensa_update_window(core);
	compare(core, 1U, UINT64_MAX);
	if (xtensa_jit_native_count(device, id) != count + native) {
		fprintf(stderr, "%s expected native %u, pc %08x ps %08x window %u start %08x\n",
			xtensa_instructions[id].name, native, core->reg.pc, core->reg.ps,
			core->reg.window_base, core->reg.window_start);
		check(FALSE, "window instruction path");
	}
}

static void window_guards(void)
{
	TargetCoreType *core = &virtual_cpu.cores[0].core;
	uint32 base;

	xtensa_jit_clear(&virtual_cpu.target_state.device);
	put(START, 0x004136U);	/* entry a1, 32 */
	put(START + 4U, 0x004436U);	/* illegal frame register */
	put(put(START + 8U, 0x001120U), SPIN);	/* movsp a1, a2 */
	for (base = 0U; base < XTENSA_WINDOW_STEPS; base++) {
		uint32 steps = base % 4U;
		uint32 ps = XTENSA_PS_WOE | (steps << XTENSA_PS_CALLINC_SHIFT);
		uint32 caller = (base + XTENSA_WINDOW_STEPS - 1U) % XTENSA_WINDOW_STEPS;
		uint32 next = (base + 1U) % XTENSA_WINDOW_STEPS;

		initial(core, START, base);
		core->reg.ps = ps;
		core->reg.window_start |= 1U << next;
		check_window(core, XTENSA_ENTRY, steps == 0U);
		initial(core, START, base);
		core->reg.ps = ps;
		check_window(core, XTENSA_ENTRY, TRUE);
		/* A fallthrough across LEND repeats with the new window. */
		initial(core, START, base);
		core->reg.ps = ps;
		core->reg.lend = START + 3U;
		core->reg.lcount = 1U;
		check_window(core, XTENSA_ENTRY, TRUE);
		check(core->reg.pc == START && core->reg.lcount == 0U, "entry at loop end");
		initial(core, START, base);
		core->reg.ps = ps ^ XTENSA_PS_CALLINC;
		check_window(core, XTENSA_ENTRY, FALSE);
		initial(core, START, base);
		core->reg.ps = ps & ~XTENSA_PS_WOE;
		check_window(core, XTENSA_ENTRY, FALSE);
		initial(core, START, base);
		core->reg.ps = ps | XTENSA_PS_EXCM;
		check_window(core, XTENSA_ENTRY, FALSE);
		initial(core, START + 4U, base);
		core->reg.ps = ps;
		check_window(core, XTENSA_ENTRY, FALSE);

		initial(core, START + 8U, base);
		core->reg.ps = ps;
		check_window(core, XTENSA_MOVSP, FALSE);
		initial(core, START + 8U, base);
		core->reg.ps = ps;
		core->reg.window_start |= 1U << caller;
		check_window(core, XTENSA_MOVSP, TRUE);
		initial(core, START + 8U, base);
		core->reg.ps = ps | XTENSA_PS_EXCM;
		check_window(core, XTENSA_MOVSP, TRUE);
	}
}

static void return_guards(void)
{
	uint32 base;

	for (base = 0U; base < XTENSA_WINDOW_STEPS; base++) {
		TargetCoreType *core = &virtual_cpu.cores[base & 1U].core;
		uint32 id = base & 1U ? XTENSA_RETW_N : XTENSA_RETW;
		uint32 steps;

		put(START, xtensa_instructions[id].match);
		for (steps = 0U; steps <= 3U; steps++) {
			uint32 distance;

			for (distance = 0U; distance <= 3U; distance++) {
				uint32 caller = (base + XTENSA_WINDOW_STEPS - distance) % XTENSA_WINDOW_STEPS;

				initial(core, START, base);
				core->reg.ps = XTENSA_PS_WOE;
				core->reg.window_start |= 1U << caller;
				*xtensa_ar(core, 0) = (steps << 30) | 0x378401U;
				check_window(core, id, steps != 0U && steps == distance);
			}
		}
		/* A farther caller with the right size cannot hide a nearer one. */
		initial(core, START, base);
		core->reg.ps = XTENSA_PS_WOE;
		core->reg.window_start |= 1U << ((base + 15U) % 16U);
		core->reg.window_start |= 1U << ((base + 13U) % 16U);
		*xtensa_ar(core, 0) = 3U << 30;
		check_window(core, id, FALSE);
		initial(core, START, base);
		core->reg.window_start |= 1U << ((base + 15U) % 16U);
		*xtensa_ar(core, 0) = 1U << 30;
		check_window(core, id, FALSE);
	}
}

/* The window handlers use negative word offsets from the next stack pointer. */
static uint32 spill(uint32 pc, std_bool load, uint32 reg, uint32 sp, uint32 words)
{
	uint32 op = load ? 0x090000U : 0x490000U;

	return put(pc, op | ((16U - words) << 12) | (sp << 8) | (reg << 4));
}

static void window_vectors(uint32 steps)
{
	uint32 count = steps * XTENSA_WINDOW_UNIT;
	uint32 vector = BASE + (steps - 1U) * 0x80U;
	uint32 pc = spill(vector, FALSE, 0U, count + 1U, 4U);
	uint32 i;

	/* The extra registers go below the caller's saved a0 to a3. */
	if (count > 4U) {
		pc = spill(pc, TRUE, 0U, 1U, 3U);
	}
	for (i = 1U; i < 4U; i++) {
		pc = spill(pc, FALSE, i, count + 1U, 4U - i);
	}
	for (i = 4U; i < count; i++) {
		pc = spill(pc, FALSE, i, 0U, count + 4U - i);
	}
	put(pc, 0x3400U);	/* rfwo */

	pc = spill(vector + 0x40U, TRUE, 1U, count + 1U, 3U);
	pc = spill(pc, TRUE, 0U, count + 1U, 4U);
	if (count > 4U) {
		pc = spill(pc, TRUE, count - 1U, 1U, 3U);
	}
	for (i = 2U; i < 4U; i++) {
		pc = spill(pc, TRUE, i, count + 1U, 4U - i);
	}
	for (i = 4U; i < count; i++) {
		pc = spill(pc, TRUE, i, count - 1U, count + 4U - i);
	}
	put(pc, 0x3500U);	/* rfwu */
}

static uint32 direct_call(uint32 pc, uint32 target, uint32 steps)
{
	uint32 offset = target - (pc & ~3U) - 4U;

	return put(pc, (offset << 4) | (steps << 4) | 5U);
}

static void deep_calls(void)
{
	uint32 steps;

	for (steps = 1U; steps <= 3U; steps++) {
		uint32 function = BASE + 0x500U;
		uint32 i;

		window_vectors(steps);
		put(direct_call(START, function, steps), SPIN);
		for (i = 0U; i < XTENSA_WINDOW_STEPS; i++) {
			uint32 pc = put(function, 0x008136U);	/* entry a1, 64 */

			if (i + 1U < XTENSA_WINDOW_STEPS) {
				pc = direct_call(pc, function + 16U, steps);
			}
			put(pc, i & 1U ? 0xf01dU : 0x90U);
			function += 16U;
		}
		for (i = 0U; i < XTENSA_WINDOW_STEPS; i++) {
			TargetCoreType *core = &virtual_cpu.cores[i & 1U].core;
			uint32 sp = DATA + 0xf00U;
			uint32 caller = sp + 64U;
			uint32 batch;

			initial(core, START, i);
			core->reg.ps = XTENSA_PS_WOE;
			*xtensa_ar(core, 1) = sp;
			check(esp32s3_device_write(sp - 12U, &caller, sizeof(caller)), "caller stack");
			xtensa_update_window(core);
			for (batch = 0U; batch < 8U && !core->is_halt; batch++) {
				compare(core, 100U, UINT64_MAX);
			}
			check(core->is_halt && core->reg.pc == START + 3U, "deep calls returned");
			check(core->reg.epc[1] == BASE + 0x506U, "last underflow");
			check(core->reg.window_base == i && core->reg.window_start == (1U << i)
				&& *xtensa_ar(core, 1) == sp, "restored window");
		}
	}
}

static uint32 start_call(TargetCoreType *core, uint32 function, uint32 n)
{
	uint32 id = core->core_id;
	uint32 steps = 1U + (n + id) % 3U;
	uint32 pc = START + steps * 16U + id * 0x40U;

	initial(core, pc, n + id * 8U);
	core->reg.ps = XTENSA_PS_WOE;
	*xtensa_ar(core, 1) = DATA + id * 0x100U;
	*xtensa_ar(core, 2) = 5U;
	*xtensa_ar(core, steps * XTENSA_WINDOW_UNIT) = function;
	xtensa_update_window(core);
	return pc;
}

static void shared_function(void)
{
	uint32 function = BASE + 0x500U;
	uint32 steps;
	uint32 n;

	xtensa_jit_clear(&virtual_cpu.target_state.device);
	put(put(function, 0x004136U), 0xf01dU);	/* entry a1, 32, retw.n */
	for (steps = 1U; steps <= 3U; steps++) {
		uint32 pc = START + steps * 16U;
		uint32 reg = steps * XTENSA_WINDOW_UNIT;

		/* Both kinds of call end the loop. CALLX reads its own link register. */
		pc = put(pc, 0x029276U);	/* loopnez a2, pc + 6 */
		pc = direct_call(pc, function, steps);
		put(put(pc, 0x01c222U), SPIN);
		pc = put(START + 0x40U + steps * 16U, 0x02a276U);	/* loopgtz */
		pc = put(pc, 0xc0U | (steps << 4) | (reg << 8));
		put(put(pc, 0x01c222U), SPIN);
	}
	for (n = 0U; n < 48U; n++) {
		uint32 id;

		for (id = 0U; id < 2U; id++) {
			TargetCoreType *core = &virtual_cpu.cores[id].core;

			start_call(core, function, n);
			compare(core, 3U, UINT64_MAX);
			check(core->reg.pc == function + 3U && *xtensa_ar(core, 1) == DATA + id * 0x100U - 32U,
				"shared function entry");
		}
		for (id = 0U; id < 2U; id++) {
			TargetCoreType *core = &virtual_cpu.cores[id].core;

			compare(core, 2U, UINT64_MAX);
			check(core->reg.window_base == (n + id * 8U) % XTENSA_WINDOW_STEPS
				&& core->reg.lcount == 4U && *xtensa_ar(core, 2) == 6U, "return at loop end");
		}
	}
	/* Reuse both loop exits and the links across changes of window. */
	for (n = 0U; n < 96U; n++) {
		TargetCoreType *core = &virtual_cpu.cores[n & 1U].core;
		uint32 pc = start_call(core, function, n / 2U);

		compare(core, 5U, UINT64_MAX);
		check(core->reg.pc == pc + 9U && *xtensa_ar(core, 2) == 6U, "linked call and return");
		start_call(core, function, n / 2U);
		*xtensa_ar(core, 2) = core->core_id == 0U ? 0U : UINT32_MAX;
		core->reg.lcount = 3U;
		compare(core, 2U, UINT64_MAX);
		check(core->reg.pc == pc + 9U && core->reg.lcount == 3U, "skipped loop");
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

/* One access in a block that can run with a budget of one. Check the
 * path as well as the result, since a correct C call can hide a miss. */
static void check_access(CoreIdType id, uint32 word, uint32 address, std_bool enabled, std_bool hit)
{
	XtensaDeviceState *device = &virtual_cpu.target_state.device;
	TargetCoreType *core = &virtual_cpu.cores[id].core;
	XtensaInstruction insn;
	uint64 before;

	check(xtensa_decode(word, START, &insn), "access encoding");
	put(put(START, word), SPIN);
	initial(core, START, 0U);
	set_address(core, &insn, address);
	core->reg.cpenable = enabled ? XTENSA_CPENABLE_FPU : 0U;
	core->reg.fr[insn.operand[0]] = 0xffedcba9U;
	if (insn.operand[0] != insn.operand[1]) {
		*xtensa_ar(core, insn.operand[0]) = 0x89abcdefU;
	}
	before = xtensa_jit_native_count(device, insn.id);
	compare(core, 1U, UINT64_MAX);
	check(xtensa_jit_native_count(device, insn.id) == before + hit, "unexpected memory path");
}

static void alignments(void)
{
	/* a2, a1, 0. The second page and its successor are both data. */
	static const struct {
		uint32 word;
		uint32 size;
	} ops[] = {
		{ 0x000122U, 1U }, { 0x004122U, 1U },
		{ 0x001122U, 2U }, { 0x009122U, 2U }, { 0x005122U, 2U },
		{ 0x002122U, 4U }, { 0x006122U, 4U },
		{ 0x0128U, 4U }, { 0x0129U, 4U },
	};
	uint32 end = DATA + XTENSA_PAGE_SIZE;
	uint32 i;

	xtensa_jit_clear(&virtual_cpu.target_state.device);
	memset(ram + XTENSA_PAGE_SIZE, 0x9a, 2U * XTENSA_PAGE_SIZE);
	for (i = 0U; i < sizeof(ops) / sizeof(ops[0]); i++) {
		uint32 word = ops[i].word;
		uint32 size = ops[i].size;
		uint32 offset;

		check_access(0U, word, DATA, TRUE, i != 0U && i != 1U);
		for (offset = 0U; offset < 4U; offset++) {
			check_access(1U, word, DATA + 32U + offset, TRUE, TRUE);
			check_access(0U, word, end - 4U + offset, TRUE, offset + size <= 4U);
		}
	}
	/* The destination takes the place of the base, even on the first miss. */
	xtensa_jit_clear(&virtual_cpu.target_state.device);
	check_access(0U, 0x012112U, DATA + 1U, TRUE, FALSE);
	check_access(1U, 0x012112U, DATA + 3U, TRUE, TRUE);
	check_access(0U, 0x006112U, DATA + 1U, TRUE, FALSE);
	check_access(1U, 0x006112U, DATA + 3U, TRUE, TRUE);
	xtensa_jit_clear(&virtual_cpu.target_state.device);
	check_access(0U, 0x012112U, DATA + 1U, TRUE, FALSE);
	check_access(0U, 0x006112U, DATA + 1U, TRUE, FALSE);
	/* S32C1I, L32E and S32E still call their executors with warm tables. */
	check_access(0U, 0x00e122U, DATA, TRUE, FALSE);
	check_access(0U, 0x092100U, DATA, TRUE, FALSE);
	check_access(0U, 0x492100U, DATA, TRUE, FALSE);
	/* Four bytes of this view belong to the code page. */
	check_access(0U, 0x006122U, OVERLAP + 8U, TRUE, FALSE);
	check_access(0U, 0x006122U, OVERLAP + 8U, TRUE, FALSE);
}

static void faults(void)
{
	TargetCoreType *core = &virtual_cpu.cores[0].core;
	uint32 address = 0x123U;

	rom[1] = 0x7bU;
	check_access(0U, 0x002122U, ROM + 1U, TRUE, FALSE);
	check_access(0U, 0x002122U, ROM + 1U, TRUE, TRUE);
	check_access(0U, 0x006122U, ROM + 1U, TRUE, FALSE);
	check(core->fault_address == ROM + 1U && rom[1] == 0x7bU, "ROM write");
	check_access(0U, 0x002122U, address, TRUE, FALSE);
	check(core->reg.exccause == XTENSA_CAUSE_LOAD_PROHIBITED && core->reg.excvaddr == address
		&& core->reg.epc[1] == START, "load exception");
	check_access(0U, 0x006122U, address, TRUE, FALSE);
	check(core->reg.exccause == XTENSA_CAUSE_STORE_PROHIBITED && core->reg.excvaddr == address
		&& core->reg.epc[1] == START, "store exception");
	check_access(0U, 0x002122U, MMIO, TRUE, FALSE);
	check(device_clock == 1U && *xtensa_ar(core, 2) == 1U, "device read");
	check_access(0U, 0x006122U, MMIO, TRUE, FALSE);
	check(device_clock == 1U && device_value == 0x89abcdefU, "device write");
}

static void fpu_accesses(void)
{
	TargetCoreType *core = &virtual_cpu.cores[0].core;
	uint32 address = DATA + 13U;
	/* Post-increment by an immediate or by the base register itself. */
	static const uint32 ops[] = { 0x018123U, 0x01c123U, 0x182110U, 0x582110U };
	uint32 i;

	xtensa_jit_clear(&virtual_cpu.target_state.device);
	for (i = 0U; i < sizeof(ops) / sizeof(ops[0]); i++) {
		check_access(0U, ops[i], address, TRUE, i >= 2U);
		check_access(0U, ops[i], address, TRUE, TRUE);
		check(*xtensa_ar(core, 1) == address + (i < 2U ? 4U : address), "FPU address update");
		check_access(0U, ops[i], address, FALSE, FALSE);
		check(core->reg.exccause == XTENSA_CAUSE_COPROCESSOR0 && *xtensa_ar(core, 1) == address
			&& core->reg.fr[2] == 0xffedcba9U, "disabled FPU");
		check_access(0U, ops[i], 0x123U, TRUE, FALSE);
		check(*xtensa_ar(core, 1) == 0x123U && core->reg.fr[2] == 0xffedcba9U, "faulting FPU access");
	}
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

static void store_code(CoreIdType id, uint32 address, uint32 word, std_bool hit)
{
	XtensaDeviceState *device = &virtual_cpu.target_state.device;
	TargetCoreType *core = &virtual_cpu.cores[id].core;
	uint64 before = xtensa_jit_native_count(device, XTENSA_S32I);

	put(put(START, 0x006102U), SPIN);
	initial(core, START, 0U);
	*xtensa_ar(core, 1) = address;
	*xtensa_ar(core, 0) = word;
	compare(core, 1U, UINT64_MAX);
	if (xtensa_jit_native_count(device, XTENSA_S32I) != before + hit) {
		fprintf(stderr, "core %u store to %x, expected hit %u\n", (uint32)id, address, (uint32)hit);
		check(FALSE, "code page write");
	}
}

static void run_code(CoreIdType id, uint32 pc, uint32 increment)
{
	TargetCoreType *core = &virtual_cpu.cores[id].core;

	initial(core, pc, 0U);
	*xtensa_ar(core, 2) = 0U;
	compare(core, 1U, UINT64_MAX);
	check(*xtensa_ar(core, 2) == increment, "changed instruction");
}

static void code_pages(void)
{
	XtensaDeviceState *device = &virtual_cpu.target_state.device;
	TargetCoreType *core = &virtual_cpu.cores[0].core;
	uint32 pc = DATA + 0x200U;
	uint32 alias = ALIAS + pc - BASE;
	uint32 word = 0x03c222U;
	uint32 id;

	put(pc + 3U, SPIN);
	for (id = 0U; id < 2U; id++) {
		/* Fill the data view before the first translation of the code view.
		 * Change an earlier block on this core, then on the other core. */
		xtensa_jit_clear(device);
		store_code(0U, alias, 0x0601c222U, FALSE);
		store_code(1U, alias, 0x0601c222U, TRUE);
		run_code(id, pc, 1U);
		store_code(0U, alias, 0x0602c222U, FALSE);
		run_code(id, pc, 2U);
		check(esp32s3_device_write(alias, &word, 3U), "device changes code");
		run_code(id, pc, 3U);
		/* Once the last block is gone the page can be written directly again. */
		store_code(0U, pc, 0x0601c222U, FALSE);
		store_code(0U, pc, 0x0601c222U, FALSE);
		store_code(0U, pc, 0x0601c222U, TRUE);
	}
	/* A mark alone protects the page, even through the other view. */
	xtensa_jit_clear(device);
	store_code(0U, alias, 0x0601c222U, FALSE);
	store_code(1U, alias, 0x0601c222U, TRUE);
	initial(core, START, 0U);
	core->reg.lend = pc;
	*xtensa_ar(core, 1) = alias;
	*xtensa_ar(core, 0) = 0x0601c222U;
	compare(core, 1U, UINT64_MAX);
	store_code(1U, alias, 0x0602c222U, FALSE);
	store_code(1U, pc, 0x0601c222U, FALSE);
}

static void literals(void)
{
	TargetCoreType *core = &virtual_cpu.cores[0].core;
	uint32 literal = BASE + 0x3fcU;
	uint32 value = 0x12345678U;

	/* l32r a2, literal. A guest store changes the word outside the block. */
	put(put(START, 0xfffe21U), SPIN);
	check(esp32s3_device_write(literal, &value, 4U), "literal");
	initial(core, START, 0U);
	compare(core, 1U, UINT64_MAX);
	check(*xtensa_ar(core, 2) == value, "first literal");
	put(put(START + 16U, 0x006102U), SPIN);
	initial(core, START + 16U, 0U);
	*xtensa_ar(core, 1) = ALIAS + literal - BASE;
	*xtensa_ar(core, 0) = ~value;
	compare(core, 1U, UINT64_MAX);
	initial(core, START, 0U);
	compare(core, 1U, UINT64_MAX);
	check(*xtensa_ar(core, 2) == ~value, "changed literal");
	/* An unmapped target in the chip's address range stops the simulator. */
	put(START, 0x000021U);
	initial(core, START, 0U);
	compare(core, 1U, UINT64_MAX);
	check(core->fault != NULL && core->fault_address == BASE - 0x40000U + 0x404U, "unmapped literal");
}

static void turns(void)
{
	XtensaDeviceState *device = &virtual_cpu.target_state.device;
	uint32 pc = put(START, 0x002122U);
	uint32 i;

	/* Both cores increment the same word with the same linked blocks. */
	pc = put(pc, 0x01c222U);
	pc = put(pc, 0x006122U);
	put(pc, 0x0003a0U);
	xtensa_jit_clear(device);
	memset(ram + XTENSA_PAGE_SIZE, 0, 4U);
	for (i = 0U; i < 2U; i++) {
		TargetCoreType *core = &virtual_cpu.cores[i].core;

		initial(core, START, 0U);
		*xtensa_ar(core, 1) = DATA;
		*xtensa_ar(core, 3) = START;
	}
	for (i = 0U; i < 32U; i++) {
		TargetCoreType *core = &virtual_cpu.cores[i & 1U].core;

		compare(core, 12U, UINT64_MAX);
		check(*xtensa_ar(core, 2) == (i + 1U) * 3U, "alternating cores");
	}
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

/* The interrupt comes before the next instruction, not at the end of the block or of the blocks behind it. */
static void read_raises(void)
{
	TargetCoreType *core = &virtual_cpu.cores[0].core;
	uint32 pc;
	uint32 i;

	put(BASE + 0x300U, SPIN);	/* the vector */
	pc = put(START, 0x0128U);	/* l32i.n a2, a1, 0 */
	for (i = 0U; i < 10U; i++) {
		pc = put(pc, NOP);
	}
	put(pc, SPIN);
	initial(core, START, 0U);
	core->reg.intenable = 1U;
	xtensa_update_interrupts(core);
	*xtensa_ar(core, 1) = RAISING;
	compare(core, 30U, UINT64_MAX);
	check(core->reg.epc[1] == START + 2U, "interrupt behind the read");
}

int main(void)
{
	XtensaDeviceState *device = &virtual_cpu.target_state.device;

	mpu_address_map.dynamic_map = regions;
	mpu_address_map.dynamic_map_num = sizeof(regions) / sizeof(regions[0]);
	virtual_cpu.core_id_num = CPU_CONFIG_CORE_NUM;
	cpu_init();
	virtual_cpu.halt.spin_halt = TRUE;
	xtensa_jit_init(device);
	check(device->jit != NULL, "JIT unavailable");
	xtensa_jit_count_native(device);
	single_instructions();
	random_programs();
	loops();
	window_guards();
	return_guards();
	deep_calls();
	shared_function();
	boundaries();
	links();
	alignments();
	faults();
	fpu_accesses();
	writes();
	read_raises();
	code_pages();
	literals();
	turns();
	mixed();
	warmup();
	printf("%u batches matched\n", cases);
	xtensa_cpu_destroy();
	return 0;
}
