/* One translation domain for the two cores. A block owns copies of the
 * decoded instructions: either core can evict or grow its decode pages.
 */
#include "xtensa_jit_emit.h"
#include "cpuemu_ops.h"
#include "mpu.h"
#include "mpu_ops.h"
#include <stdlib.h>
#include <string.h>

#define MAX_LENGTH 64U
#define SHORT_LENGTH 8U
#define CACHE_CAPACITY 65536U
#define PAGE_BUCKETS 4096U
#define HOT_BUCKETS 16384U
#define EMPTY_TAG UINT64_MAX

typedef struct {
	XtensaDecodedInstruction entry;
	uint32 pc;
	std_bool marked;
	std_bool terminal;
} Step;

typedef struct Block {
	struct Block *next;
	struct Block *dirty_next;
	uint32 pc;
	uint32 end;
	uint32 key;
	uint32 length;
	uint32 window_steps;
	std_bool dirty;
	Step steps[];
} Block;

typedef struct Page Page;
typedef struct HostPage {
	struct HostPage *next;
	Page *page;
} HostPage;

struct Page {
	Page *next;
	uint32 address;
	uint8 *memory;
	std_bool has_marks;
	uint8 marks[XTENSA_PAGE_SIZE / 8U];
	Block *blocks;
	/* A guest page can straddle two aligned host pages. */
	HostPage host[2];
};

typedef struct {
	uint64 tag;
	uint32 visits;
} Hot;

typedef struct {
	uint32 lend;
	uint32 following;
	std_bool straight;
} CoreHistory;

struct XtensaJitState {
	AthrillJitState *domain;
	AthrillJitCache *cache;
	XtensaJitCtx ctx;
	Page *pages[PAGE_BUCKETS];
	HostPage *host[PAGE_BUCKETS];
	Hot hot[HOT_BUCKETS];
	CoreHistory history[CPU_CONFIG_CORE_NUM];
	Block *dirty;
	uint32 inserts;
	uint32 after;
	uint32 idle_pc;
	std_bool running;
	std_bool report;
	std_bool count_native;
	uint64 interpreted;
	uint64 drops;
	uint64 calls[XTENSA_INSTRUCTION_NUM];
};

typedef struct XtensaJitState Jit;

static uint32 bucket(uintptr_t address)
{
	return (address / XTENSA_PAGE_SIZE) % PAGE_BUCKETS;
}

static Page *page_for(Jit *jit, uint32 address, std_bool create)
{
	Page **head = &jit->pages[bucket(address)];
	Page *page;

	for (page = *head; page != NULL; page = page->next) {
		if (page->address == address) {
			return page;
		}
	}
	if (!create) {
		return NULL;
	}
	page = calloc(1U, sizeof(*page));
	if (page != NULL) {
		page->address = address;
		page->next = *head;
		*head = page;
	}
	return page;
}

/* A speculative lookup (e.g. LEND after a reset) must not print an MPU
 * diagnostic into the console. Only dynamic regions hold RAM and ROM. */
uint8 *xtensa_jit_host(CoreIdType id, uint32 address, uint32 size)
{
	uint32 i;

	for (i = 0U; i < mpu_address_map.dynamic_map_num; i++) {
		const MpuAddressRegionType *region = &mpu_address_map.dynamic_map[i];
		uint8 *memory;

		if (region->size >= size && address - region->start <= region->size - size
			&& mpu_get_host_memory(id, address, size, FALSE, &memory) == STD_E_OK) {
			return memory;
		}
	}
	return NULL;
}

static std_bool index_memory(Jit *jit, Page *page, CoreIdType id)
{
	if (page->memory != NULL) {
		return TRUE;
	}
	page->memory = xtensa_jit_host(id, page->address, XTENSA_PAGE_SIZE);
	if (page->memory == NULL) {
		return FALSE;
	}
	uintptr_t start = (uintptr_t)page->memory;
	uint32 count = (start & XTENSA_PAGE_MASK) == 0U ? 1U : 2U;
	uint32 i;

	for (i = 0U; i < count; i++) {
		HostPage **head = &jit->host[bucket(start + i * XTENSA_PAGE_SIZE)];

		page->host[i].page = page;
		page->host[i].next = *head;
		*head = &page->host[i];
	}
	return TRUE;
}

static std_bool overlaps(uintptr_t a, uintptr_t b)
{
	return a < b + XTENSA_PAGE_SIZE && b < a + XTENSA_PAGE_SIZE;
}

/* Guest aliases and even differently aligned views can cover the same bytes. */
static void protect(Jit *jit, const Page *page)
{
	uint32 i;

	for (i = 0U; i < XTENSA_JIT_PAGES; i++) {
		XtensaJitPage *entry = &jit->ctx.write[i];

		if (entry->tag != EMPTY_TAG && overlaps((uintptr_t)page->memory, entry->tag + entry->bias)) {
			entry->tag = EMPTY_TAG;
		}
	}
}

static std_bool has_code(const Jit *jit, uintptr_t start)
{
	uint32 count = (start & XTENSA_PAGE_MASK) == 0U ? 1U : 2U;
	uint32 i;

	for (i = 0U; i < count; i++) {
		HostPage *host;

		for (host = jit->host[bucket(start + i * XTENSA_PAGE_SIZE)]; host != NULL; host = host->next) {
			const Page *page = host->page;

			if ((page->blocks != NULL || page->has_marks) && overlaps(start, (uintptr_t)page->memory)) {
				return TRUE;
			}
		}
	}
	return FALSE;
}

/* The executor supplies the actual address, even when a load replaces its base. */
void xtensa_jit_fill(const TargetCoreType *core, uint32 address, std_bool write)
{
	Jit *jit = virtual_cpu.target_state.device.jit;
	const XtensaMemoryWindow *window = &core->memory_window;
	uint32 base = address & ~XTENSA_PAGE_MASK;
	uint32 index = (base / XTENSA_PAGE_SIZE) % XTENSA_JIT_PAGES;
	XtensaJitPage *entry;
	uint8 *memory;

	if (jit == NULL || !jit->running) {
		return;
	}
	if (window->size < XTENSA_PAGE_SIZE || base - window->start > window->size - XTENSA_PAGE_SIZE) {
		return;
	}
	entry = write ? &jit->ctx.write[index] : &jit->ctx.read[index];
	if (entry->tag == base || mpu_get_host_memory(core->core_id, base, XTENSA_PAGE_SIZE, write, &memory) != STD_E_OK) {
		return;
	}
	if (write && has_code(jit, (uintptr_t)memory)) {
		return;
	}
	entry->bias = (uint64)(uintptr_t)memory - base;
	entry->tag = base;
}

static void clear_tables(Jit *jit)
{
	uint32 i;

	for (i = 0U; i < XTENSA_JIT_PAGES; i++) {
		jit->ctx.read[i].tag = EMPTY_TAG;
		jit->ctx.write[i].tag = EMPTY_TAG;
	}
}

/* A stale lookup frees the code and unlinks its exits, including indirect ones. */
static void drop(Jit *jit, Page *page, Block *block)
{
	Block **place = &page->blocks;

	while (*place != block) {
		place = &(*place)->next;
	}
	*place = block->next;
	(void)athrill_jit_cache_lookup(jit->cache, block->pc, block->key, 1U);
	free(block);
	jit->drops++;
}

static void drop_dirty(Jit *jit)
{
	while (jit->dirty != NULL) {
		Block *block = jit->dirty;
		Page *page = page_for(jit, block->pc & ~XTENSA_PAGE_MASK, FALSE);

		jit->dirty = block->dirty_next;
		drop(jit, page, block);
	}
}

static void invalidate(Jit *jit, Page *page, uintptr_t start, uintptr_t end)
{
	Block *block;
	Block *next;

	for (block = page->blocks; block != NULL; block = next) {
		uintptr_t base = (uintptr_t)page->memory;

		next = block->next;
		if (block->dirty || end <= base + (block->pc - page->address)
			|| start >= base + (block->end - page->address)) {
			continue;
		}
		/* A store can be calling us from the very code it overwrote. */
		if (jit->running) {
			block->dirty = TRUE;
			block->dirty_next = jit->dirty;
			jit->dirty = block;
		}
		else {
			drop(jit, page, block);
		}
	}
}

void xtensa_jit_written(XtensaDeviceState *device, const uint8 *memory, uint32 size)
{
	Jit *jit = device->jit;
	uintptr_t start = (uintptr_t)memory;
	uintptr_t end = start + size;
	uintptr_t address;

	if (jit == NULL || size == 0U) {
		return;
	}
	for (address = start & ~(uintptr_t)XTENSA_PAGE_MASK; address < end; address += XTENSA_PAGE_SIZE) {
		HostPage *host;

		for (host = jit->host[bucket(address)]; host != NULL; host = host->next) {
			Page *page = host->page;
			uintptr_t base = (uintptr_t)page->memory;

			if (overlaps(address, base)) {
				invalidate(jit, page, start, end);
			}
		}
	}
}

static std_bool marked(const Page *page, uint32 pc)
{
	uint32 offset = pc & XTENSA_PAGE_MASK;

	return (page->marks[offset / 8U] & (1U << (offset % 8U))) != 0U;
}

static std_bool mark_end(Jit *jit, CoreIdType id, uint32 pc)
{
	Page *page = page_for(jit, pc & ~XTENSA_PAGE_MASK, TRUE);
	uint32 offset = pc & XTENSA_PAGE_MASK;
	Block *block;

	if (page == NULL) {
		return FALSE;
	}
	if (marked(page, pc)) {
		return TRUE;
	}
	if (!page->has_marks && index_memory(jit, page, id) && page->blocks == NULL) {
		protect(jit, page);
	}
	page->has_marks = TRUE;
	page->marks[offset / 8U] |= 1U << (offset % 8U);
	for (block = page->blocks; block != NULL; block = block->next) {
		/* An existing end needs the loop check too. */
		if (block->pc < pc && pc <= block->end) {
			while (page->blocks != NULL) {
				drop(jit, page, page->blocks);
			}
			break;
		}
	}
	return TRUE;
}

static void clear_blocks(Jit *jit, std_bool forget_marks)
{
	uint32 i;

	athrill_jit_cache_flush(jit->cache);
	jit->inserts = 0U;
	for (i = 0U; i < PAGE_BUCKETS; i++) {
		Page *page = jit->pages[i];

		while (page != NULL) {
			Page *next = page->next;

			while (page->blocks != NULL) {
				Block *block = page->blocks;

				page->blocks = block->next;
				free(block);
				jit->drops++;
			}
			if (forget_marks) {
				free(page);
			}
			page = next;
		}
	}
	if (forget_marks) {
		clear_tables(jit);
		memset(jit->pages, 0, sizeof(jit->pages));
		memset(jit->host, 0, sizeof(jit->host));
		memset(jit->history, 0, sizeof(jit->history));
		memset(jit->hot, 0, sizeof(jit->hot));
	}
}

void xtensa_jit_clear(XtensaDeviceState *device)
{
	if (device->jit != NULL) {
		clear_blocks(device->jit, TRUE);
	}
}

/* Time starts at the first cycle of the run. A C call can be reached by
 * several chained blocks, so its offset is the running count.
 */
static void set_clock(TargetCoreType *core, XtensaJitCtx *ctx, uint64 offset)
{
	XtensaCpuClock *time = ctx->time;
	uint64 cycles = ctx->first_cycle + offset - time->cycles;

	if (cycles != 0U) {
		uint64 clocks = time->period == 0U ? cycles : xtensa_cpu_clock_until(time, cycles);

		(void)xtensa_cpu_clock_advance(time, time->clock + clocks);
	}
	*ctx->clock = time->clock;
	core->clock = time->cycles;
	core->event_test = time->cycles;
}

enum CallResult { CONTINUE, STOP, TAKEN, REPEAT };

static int execute(void *ctx_ptr, void *core_ptr, const void *arg)
{
	TargetCoreType *core = core_ptr;
	XtensaJitCtx *ctx = ctx_ptr;
	Jit *jit = ctx->device->jit;
	const Step *step = arg;
	const XtensaDecodedInstruction *entry = &step->entry;
	uint32 following = step->pc + entry->instruction.length;
	std_bool loop_end = step->marked && core->reg.lend == following && core->reg.lcount != 0U
		&& !(core->reg.ps & XTENSA_PS_EXCM);
	std_bool repeat;
	Std_ReturnType err;

	set_clock(core, ctx, ctx->done);
	core->reg.pc = step->pc;
	/* As in execute_one, a jump to the following pc still leaves the loop. */
	core->next_pc = loop_end ? UINT32_MAX : following;
	jit->calls[entry->instruction.id]++;
	err = entry->execute(core, &entry->instruction);
	repeat = loop_end && core->next_pc == UINT32_MAX;
	if (repeat) {
		core->reg.lcount--;
		core->next_pc = core->reg.lbeg;
	}
	if (err != STD_E_OK && err != XTENSA_E_EXCEPTION) {
		ctx->error = err;
		if (err != XTENSA_E_ORDER) {
			xtensa_report_stop(core, entry);
		}
		return STOP;
	}
	core->reg.pc = core->next_pc;
	ctx->exception = err == XTENSA_E_EXCEPTION;
#ifdef ATHRILL_ENABLE_POLL_FAST_FORWARD
	if (ctx->device->poll_stop) {
		return STOP;
	}
#endif
	/* Also a read of a register can bring an interrupt before the end that the budget knows. */
	if (err != STD_E_OK || step->terminal || ctx->device->tick_now || core->is_halt || jit->dirty != NULL
		|| core->event_clock < ctx->first_cycle + ctx->budget) {
		return STOP;
	}
	if (repeat) {
		return REPEAT;
	}
	if (xtensa_jit_branch(entry->instruction.id) && (loop_end || core->reg.pc != following)) {
		return TAKEN;
	}
	return core->reg.pc == following ? CONTINUE : STOP;
}

static void call(XtensaJitEmit *emit, const Step *step)
{
	AthrillJitBuilder *b = emit->builder;
	const XtensaInstruction *insn = emit->instruction;

	athrill_jit_mov(b, JIT_CTX(done), athrill_jit_done());
	athrill_jit_call(b, execute, step);
	/* The dispatcher removes the last count on an error or an ordered retry. */
	athrill_jit_count(b, 1U);
	if (xtensa_jit_branch(insn->id)) {
		AthrillJitLabel *next = athrill_jit_label_new(b);

		athrill_jit_jump_if(b, ATHRILL_JIT_NE, athrill_jit_result(), athrill_jit_imm(TAKEN), next);
		xtensa_jit_direct(emit, insn->operand[insn->operand_count - 1U]);
		athrill_jit_label_place(b, next);
	}
	if (step->marked && !step->terminal) {
		AthrillJitLabel *next = athrill_jit_label_new(b);

		athrill_jit_jump_if(b, ATHRILL_JIT_NE, athrill_jit_result(), athrill_jit_imm(REPEAT), next);
		xtensa_jit_repeat(emit);
		athrill_jit_label_place(b, next);
	}
	athrill_jit_exit_if(b, ATHRILL_JIT_NE, athrill_jit_result(), athrill_jit_imm(CONTINUE));
}

static void emit_step(XtensaJitEmit *emit, const Step *step, std_bool last)
{
	AthrillJitBuilder *b = emit->builder;

	emit->pc = step->pc;
	emit->instruction = &step->entry.instruction;
	emit->following = step->pc + emit->instruction->length;
	emit->marked = step->marked;
	emit->slow = NULL;
	emit->miss = NULL;
	if (!xtensa_jit_emit(emit)) {
		call(emit, step);
		if (last && !step->terminal) {
			xtensa_jit_direct(emit, emit->following);
		}
		return;
	}
	if (emit->slow != NULL || emit->miss != NULL) {
		AthrillJitLabel *resume = athrill_jit_label_new(b);

		athrill_jit_jump(b, resume);
		if (emit->miss != NULL) {
			athrill_jit_label_place(b, emit->miss);
			if (emit->count_native) {
				athrill_jit_alu(b, ATHRILL_JIT_ADD, JIT_CTX(misses), JIT_CTX(misses), athrill_jit_imm(1));
			}
		}
		if (emit->slow != NULL) {
			athrill_jit_label_place(b, emit->slow);
		}
		call(emit, step);
		athrill_jit_label_place(b, resume);
	}
	if (last && !step->terminal) {
		xtensa_jit_fallthrough(emit);
	}
}

static AthrillJitCode *compile(Jit *jit, const TargetCoreType *core, const Block *block)
{
	AthrillJitBuilder *b = athrill_jit_builder_create_in(jit->domain);
	XtensaJitEmit emit = { .builder = b, .core = core, .key = block->key, .count_native = jit->count_native };
	AthrillJitOperand limit = athrill_jit_temp(0U, 8U);
	uint32 i;

	if (b == NULL) {
		return NULL;
	}
	/* Every link comes here, including a back edge to this same block. */
	athrill_jit_alu(b, ATHRILL_JIT_ADD, limit, athrill_jit_done(), athrill_jit_imm(block->length));
	athrill_jit_exit_if(b, ATHRILL_JIT_GTU, limit, JIT_CTX(budget));
	athrill_jit_exit_if(b, ATHRILL_JIT_LTU, athrill_jit_ctx(offsetof(TargetCoreType, window_free), 4U),
		athrill_jit_imm(block->window_steps));
	if (jit->count_native) {
		athrill_jit_alu(b, ATHRILL_JIT_ADD, JIT_CTX(blocks), JIT_CTX(blocks), athrill_jit_imm(1));
	}
	for (i = 0U; i < block->length; i++) {
		emit.first = i == 0U;
		emit_step(&emit, &block->steps[i], i + 1U == block->length);
	}
	return athrill_jit_builder_finish(b);
}

static std_bool decode_step(Jit *jit, TargetCoreType *core, Page *page, Step *step)
{
	XtensaDecodedInstruction single;
	const XtensaDecodedInstruction *entry;
	const XtensaInstruction *instruction;
	uint32 pc = core->reg.pc;

	if (pc == jit->idle_pc || pc - page->address > XTENSA_PAGE_SIZE - 4U) {
		return FALSE;
	}
	if (xtensa_fetch(core, &single, &entry) != STD_E_OK || entry->execute == NULL) {
		return FALSE;
	}
	/* The block watches only its own page for writes. */
	if (entry->checked > XTENSA_PAGE_SIZE - (pc - page->address)) {
		return FALSE;
	}
	instruction = &entry->instruction;
	if (instruction->id == XTENSA_J && (uint32)instruction->operand[0] == pc) {
		return FALSE;
	}
	if (xtensa_jit_loop(instruction->id) && !mark_end(jit, core->core_id, instruction->operand[1])) {
		return FALSE;
	}
	step->entry = *entry;
	step->pc = pc;
	step->marked = marked(page, pc + instruction->length);
	step->terminal = xtensa_jit_ends(instruction);
	return TRUE;
}

static Block *build_block(Jit *jit, TargetCoreType *core, Page *page, uint32 key)
{
	Step steps[MAX_LENGTH];
	uint32 pc = core->reg.pc;
	uint32 length = 0U;
	uint32 maximum = (key & XTENSA_JIT_SHORT) ? SHORT_LENGTH : MAX_LENGTH;
	uint32 window = 0U;
	uint32 end = pc;
	Block *block;

	while (length < maximum && decode_step(jit, core, page, &steps[length])) {
		Step *step = &steps[length++];

		/* A write anywhere in the compared bytes can change the jump. */
		if (step->pc + step->entry.checked > end) {
			end = step->pc + step->entry.checked;
		}
		core->reg.pc += step->entry.instruction.length;
		if (step->entry.window_steps > window) {
			window = step->entry.window_steps;
		}
		if (step->marked || step->terminal) {
			break;
		}
	}
	if (core->reg.pc > end) {
		end = core->reg.pc;
	}
	core->reg.pc = pc;
	if (length == 0U) {
		return NULL;
	}
	block = calloc(1U, sizeof(*block) + length * sizeof(*steps));
	if (block != NULL) {
		block->pc = pc;
		block->key = key;
		block->end = end;
		block->length = length;
		block->window_steps = window;
		memcpy(block->steps, steps, length * sizeof(*steps));
	}
	return block;
}

static const AthrillJitCode *translate(Jit *jit, TargetCoreType *core, uint32 key)
{
	uint32 address = core->reg.pc & ~XTENSA_PAGE_MASK;
	Page *page = page_for(jit, address, TRUE);
	AthrillJitCode *code;
	Block *block;

	if (page == NULL || !index_memory(jit, page, core->core_id)) {
		return NULL;
	}
	block = build_block(jit, core, page, key);
	if (block == NULL) {
		return NULL;
	}
	code = compile(jit, core, block);
	if (code == NULL) {
		free(block);
		return NULL;
	}
	/* Keep metadata in step with the cache, even when slots have gone stale. */
	if (jit->inserts == CACHE_CAPACITY) {
		clear_blocks(jit, FALSE);
	}
	athrill_jit_cache_insert(jit->cache, block->pc, key, 0U, code);
	jit->inserts++;
	if (page->blocks == NULL) {
		protect(jit, page);
	}
	block->next = page->blocks;
	page->blocks = block;
	return code;
}

static std_bool hot(Jit *jit, CoreHistory *history, uint32 pc, uint32 key)
{
	uint64 tag = xtensa_jit_tag(pc, key);
	uint32 index = (uint32)((tag * UINT64_C(0x9e3779b97f4a7c15)) >> 32) % HOT_BUCKETS;
	Hot *slot = &jit->hot[index];

	if (jit->after == 0U) {
		return TRUE;
	}
	if (history->straight && history->following == pc) {
		return FALSE;
	}
	if (slot->tag != tag) {
		slot->tag = tag;
		slot->visits = 0U;
	}
	if (slot->visits < jit->after) {
		slot->visits++;
	}
	return slot->visits >= jit->after;
}

void xtensa_jit_interpreted(const TargetCoreType *core, const XtensaInstruction *instruction)
{
	Jit *jit = virtual_cpu.target_state.device.jit;

	if (jit != NULL) {
		CoreHistory *history = &jit->history[core->core_id];

		history->straight = instruction != NULL && core->next_pc == core->reg.pc + instruction->length
			&& !xtensa_jit_ends(instruction);
		history->following = core->next_pc;
		jit->interpreted++;
	}
}

static uint64 budget(const TargetCoreType *core, const XtensaCpuClock *time, uint64 last)
{
	uint64 cycles = xtensa_cpu_clock_cycles(time, last) - time->cycles + 1U;
	uint64 until_event = core->event_clock - core->clock;

	return cycles < until_event ? cycles : until_event;
}

static void link_exit(Jit *jit, const AthrillJitCode *code, uint64 tag)
{
	XtensaJitCtx *ctx = &jit->ctx;

	if (ctx->slot != 0U) {
		AthrillJitChainSlot *slot = (AthrillJitChainSlot *)(uintptr_t)ctx->slot;

		if (athrill_jit_chain_tag(slot) == tag) {
			athrill_jit_chain_link(slot, code);
		}
	}
	if (ctx->indirect != 0U) {
		athrill_jit_chain_indirect_set(tag, code);
	}
}

static const AthrillJitCode *find(Jit *jit, TargetCoreType *core, uint32 key)
{
	CoreHistory *history = &jit->history[core->core_id];
	uint32 pc = core->reg.pc;
	const AthrillJitCode *code;

	if (history->lend != core->reg.lend) {
		if (!mark_end(jit, core->core_id, core->reg.lend)) {
			return NULL;
		}
		history->lend = core->reg.lend;
	}
	code = athrill_jit_cache_lookup(jit->cache, pc, key, 0U);
	if (code == NULL && hot(jit, history, pc, key)) {
		code = translate(jit, core, key);
	}
	return code;
}

static uint32 block_key(const TargetCoreType *core)
{
	return core->reg.window_base | (core->reg.ps & XTENSA_PS_EXCM);
}

Std_ReturnType xtensa_jit_run(CpuType *cpu, CoreIdType id, XtensaCpuClock *time,
	uint64 last, uint64 *clock, uint64 *done)
{
	CpuCoreType *cpu_core = &cpu->cores[id];
	TargetCoreType *core = &cpu_core->core;
	XtensaDeviceState *device = &cpu->target_state.device;
	Jit *jit = device->jit;
	XtensaJitCtx *ctx = &jit->ctx;
	uint32 key = block_key(core);
	const AthrillJitCode *code;

	if (jit->idle_pc != cpu->halt.idle_pc) {
		/* A changed idle address can be inside any linked block. */
		clear_blocks(jit, FALSE);
		jit->idle_pc = cpu->halt.idle_pc;
	}
	code = find(jit, core, key);
	if (code == NULL) {
		return STD_E_OK;
	}
	ctx->budget = budget(core, time, last);
	ctx->first_cycle = core->clock;
	ctx->clock = clock;
	ctx->time = time;
	ctx->device = device;
	ctx->error = STD_E_OK;
	ctx->exception = FALSE;
	ctx->slot = 0U;
	ctx->indirect = 0U;
	jit->running = TRUE;
	*done = athrill_jit_code_run(code, ctx, core);
	jit->running = FALSE;
	drop_dirty(jit);
	if (*done == 0U && ctx->budget < MAX_LENGTH) {
		key |= XTENSA_JIT_SHORT;
		code = find(jit, core, key);
		if (code != NULL) {
			jit->running = TRUE;
			*done = athrill_jit_code_run(code, ctx, core);
			jit->running = FALSE;
			drop_dirty(jit);
		}
	}
	if (*done == 0U) {
		return STD_E_OK;
	}
	jit->history[id].straight = FALSE;
	if (ctx->error != STD_E_OK) {
		(*done)--;
	}
	else {
		set_clock(core, ctx, *done - 1U);
	}
	cpu_core->elaps += *done;
	core->instructions += *done - ctx->exception;
	if (ctx->slot != 0U || ctx->indirect != 0U) {
		/* Link only to an existing block. Translation and invalidation may free the slot. */
		key = block_key(core) | (key & XTENSA_JIT_SHORT);
		const AthrillJitCode *next = athrill_jit_cache_lookup(jit->cache, core->reg.pc, key, 0U);

		if (next != NULL) {
			link_exit(jit, next, xtensa_jit_tag(core->reg.pc, key));
		}
	}
	return ctx->error;
}

static void report(const Jit *jit)
{
	FILE *stream = xtensa_diagnostics();
	uint64 calls = 0U;
	uint64 top[XTENSA_INSTRUCTION_NUM];
	uint32 i;

	memcpy(top, jit->calls, sizeof(top));
	for (i = 0U; i < XTENSA_INSTRUCTION_NUM; i++) {
		calls += top[i];
	}
	fprintf(stream, "XTENSA JIT: %llu blocks, %llu native, %llu C calls, %llu interpreted, %llu drops\n",
		(unsigned long long)jit->ctx.blocks, (unsigned long long)jit->ctx.native,
		(unsigned long long)calls, (unsigned long long)jit->interpreted, (unsigned long long)jit->drops);
	fprintf(stream, "  %llu native loads, %llu native stores, %llu table misses\n",
		(unsigned long long)jit->ctx.loads, (unsigned long long)jit->ctx.stores,
		(unsigned long long)jit->ctx.misses);
	for (i = 0U; i < 10U; i++) {
		uint32 best = 0U;
		uint32 id;

		for (id = 1U; id < XTENSA_INSTRUCTION_NUM; id++) {
			if (top[id] > top[best]) {
				best = id;
			}
		}
		if (top[best] == 0U) {
			break;
		}
		fprintf(stream, "  %s: %llu\n", xtensa_instructions[best].name, (unsigned long long)top[best]);
		top[best] = 0U;
	}
}

void xtensa_jit_destroy(XtensaDeviceState *device)
{
	Jit *jit = device->jit;

	if (jit == NULL) {
		return;
	}
	device->jit = NULL;
	if (jit->report) {
		report(jit);
	}
	clear_blocks(jit, TRUE);
	athrill_jit_cache_destroy(jit->cache);
	athrill_jit_state_destroy(jit->domain);
	free(jit);
}

void xtensa_jit_init(XtensaDeviceState *device)
{
	uint32 value;
	Jit *jit;

	if (device->jit != NULL || cpuemu_get_devcfg_value("DEVICE_CONFIG_XTENSA_JIT", &value) != STD_E_OK || value != 1U) {
		return;
	}
	jit = calloc(1U, sizeof(*jit));
	if (jit == NULL) {
		fprintf(xtensa_diagnostics(), "WARNING: no memory for the JIT: the run goes on without it\n");
		return;
	}
	jit->domain = athrill_jit_state_create();
	jit->cache = athrill_jit_cache_create(CACHE_CAPACITY);
	if (jit->domain == NULL || jit->cache == NULL) {
		athrill_jit_cache_destroy(jit->cache);
		athrill_jit_state_destroy(jit->domain);
		free(jit);
		fprintf(xtensa_diagnostics(), "WARNING: the JIT did not start: the run goes on without it\n");
		return;
	}
	jit->after = XTENSA_JIT_TRANSLATE_AFTER;
	if (cpuemu_get_devcfg_value("DEVICE_CONFIG_XTENSA_JIT_AFTER", &value) == STD_E_OK) {
		jit->after = value;
	}
	jit->report = cpuemu_get_devcfg_value("DEVICE_CONFIG_XTENSA_JIT_REPORT", &value) == STD_E_OK && value == 1U;
	jit->count_native = jit->report;
	clear_tables(jit);
	device->jit = jit;
	if (xtensa_is_process()) {
		(void)atexit(xtensa_cpu_destroy);
	}
}

void xtensa_jit_count_native(XtensaDeviceState *device)
{
	device->jit->count_native = TRUE;
}

uint64 xtensa_jit_native_count(const XtensaDeviceState *device, uint32 id)
{
	return device->jit->ctx.by_id[id];
}
