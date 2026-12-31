/* Native paths in the order of the executors. Operands are in assembler order. */
#include "xtensa_jit_emit.h"

typedef AthrillJitOperand Operand;
typedef XtensaJitEmit Emit;
typedef void (*Emitter)(Emit *e, uint32 op);

typedef struct {
	Emitter emit;
	uint32 op;
} Native;

#define B e->builder
#define ID e->instruction->id
#define VALUE(n) e->instruction->operand[n]
#define IMM(n) athrill_jit_imm(n)
#define AR(n) ar(e, VALUE(n))
#define T0 athrill_jit_temp(0U, 4U)
#define T1 athrill_jit_temp(1U, 4U)
#define W0 athrill_jit_temp(0U, 8U)
#define W1 athrill_jit_temp(1U, 8U)
#define MOV(dst, src) athrill_jit_mov(B, dst, src)
#define ALU(op, dst, a, b) athrill_jit_alu(B, op, dst, a, b)
#define JUMP_IF(cond, a, b, label) athrill_jit_jump_if(B, cond, a, b, label)

static void count_native(Emit *e);
static void fallthrough(Emit *e, uint32 key);

static Operand ar(const Emit *e, uint32 number)
{
	uint32 index = xtensa_ar_index(e->core, number);

	return athrill_jit_ctx(offsetof(TargetCoreType, reg.ar) + index * sizeof(uint32), 4U);
}

static void binary(Emit *e, uint32 op)
{
	ALU(op, AR(0), AR(1), AR(2));
}

static void immediate(Emit *e, uint32 op)
{
	ALU(op, AR(0), AR(1), IMM(VALUE(2)));
}

static void scaled(Emit *e, uint32 shift)
{
	ALU(ATHRILL_JIT_SHL, T0, AR(1), IMM(shift));
	ALU(ID >= XTENSA_SUBX2 ? ATHRILL_JIT_SUB : ATHRILL_JIT_ADD, AR(0), T0, AR(2));
}

static void negate(Emit *e, uint32 op)
{
	AthrillJitLabel *done = athrill_jit_label_new(B);

	(void)op;
	MOV(T0, AR(1));
	if (ID == XTENSA_ABS) {
		JUMP_IF(ATHRILL_JIT_GES, T0, IMM(0), done);
	}
	ALU(ATHRILL_JIT_SUB, T0, IMM(0), T0);
	athrill_jit_label_place(B, done);
	MOV(AR(0), T0);
}

static void min_max(Emit *e, uint32 cond)
{
	AthrillJitLabel *done = athrill_jit_label_new(B);

	MOV(T0, AR(1));
	JUMP_IF(cond, T0, AR(2), done);
	MOV(T0, AR(2));
	athrill_jit_label_place(B, done);
	MOV(AR(0), T0);
}

static void move(Emit *e, uint32 op)
{
	(void)op;
	MOV(AR(0), ID == XTENSA_MOV_N ? AR(1) : IMM(VALUE(1)));
}

static void move_if(Emit *e, uint32 skip)
{
	AthrillJitLabel *done = athrill_jit_label_new(B);

	JUMP_IF(skip, AR(2), IMM(0), done);
	MOV(AR(0), AR(1));
	athrill_jit_label_place(B, done);
}

static void extui(Emit *e, uint32 op)
{
	(void)op;
	ALU(ATHRILL_JIT_SHR, T0, AR(1), IMM(VALUE(2)));
	ALU(ATHRILL_JIT_AND, AR(0), T0, IMM((1U << VALUE(3)) - 1U));
}

static void sign_extend(Emit *e, Operand dst, Operand src, uint32 bit)
{
	ALU(ATHRILL_JIT_SHL, dst, src, IMM(31U - bit));
	ALU(ATHRILL_JIT_SAR, dst, dst, IMM(31U - bit));
}

static void sext(Emit *e, uint32 op)
{
	(void)op;
	sign_extend(e, AR(0), AR(1), VALUE(2));
}

static void clamps(Emit *e, uint32 op)
{
	sint32 high = (sint32)((1U << VALUE(2)) - 1U);
	AthrillJitLabel *below = athrill_jit_label_new(B);
	AthrillJitLabel *done = athrill_jit_label_new(B);

	(void)op;
	MOV(T0, AR(1));
	JUMP_IF(ATHRILL_JIT_LES, T0, IMM(high), below);
	MOV(T0, IMM(high));
	athrill_jit_label_place(B, below);
	JUMP_IF(ATHRILL_JIT_GES, T0, IMM(-high - 1), done);
	MOV(T0, IMM(-high - 1));
	athrill_jit_label_place(B, done);
	MOV(AR(0), T0);
}

static void nsau(Emit *e, uint32 op)
{
	AthrillJitLabel *done = athrill_jit_label_new(B);
	uint32 shift;

	(void)op;
	MOV(T0, AR(1));
	MOV(T1, IMM(32));
	JUMP_IF(ATHRILL_JIT_EQ, T0, IMM(0), done);
	MOV(T1, IMM(0));
	for (shift = 16U; shift != 0U; shift /= 2U) {
		AthrillJitLabel *skip = athrill_jit_label_new(B);

		JUMP_IF(ATHRILL_JIT_GEU, T0, IMM(1U << (32U - shift)), skip);
		ALU(ATHRILL_JIT_SHL, T0, T0, IMM(shift));
		ALU(ATHRILL_JIT_ADD, T1, T1, IMM(shift));
		athrill_jit_label_place(B, skip);
	}
	athrill_jit_label_place(B, done);
	MOV(AR(0), T1);
}

/* Keep the pair wide so SAR = 32 selects the upper word. */
static void shift_pair(Emit *e, uint32 op)
{
	if (ID == XTENSA_SRA) {
		athrill_jit_movs(B, W0, AR(1));
	}
	else if (ID == XTENSA_SRL) {
		MOV(W0, AR(1));
	}
	else {
		ALU(ATHRILL_JIT_SHL, W0, AR(1), IMM(32));
		if (ID == XTENSA_SRC) {
			ALU(ATHRILL_JIT_OR, W0, W0, AR(2));
		}
	}
	ALU(op, W0, W0, JIT_REG(sar));
	MOV(AR(0), W0);
}

static void shift_amount(Emit *e, uint32 op)
{
	Operand sar = JIT_REG(sar);

	(void)op;
	if (ID == XTENSA_SSAI) {
		MOV(sar, IMM(VALUE(0)));
		return;
	}
	ALU(ATHRILL_JIT_AND, sar, AR(0), IMM(ID == XTENSA_SSA8L ? 3 : 31));
	if (ID == XTENSA_SSL) {
		ALU(ATHRILL_JIT_SUB, sar, IMM(32), sar);
	}
	if (ID == XTENSA_SSA8L) {
		ALU(ATHRILL_JIT_SHL, sar, sar, IMM(3));
	}
}

static void multiply16(Emit *e, uint32 op)
{
	(void)op;
	if (ID == XTENSA_MUL16S) {
		sign_extend(e, T0, AR(1), 15U);
		sign_extend(e, T1, AR(2), 15U);
	}
	else {
		ALU(ATHRILL_JIT_AND, T0, AR(1), IMM(0xffff));
		ALU(ATHRILL_JIT_AND, T1, AR(2), IMM(0xffff));
	}
	ALU(ATHRILL_JIT_MUL, AR(0), T0, T1);
}

static void multiply_high(Emit *e, uint32 op)
{
	(void)op;
	if (ID == XTENSA_MULSH) {
		athrill_jit_movs(B, W0, AR(1));
		athrill_jit_movs(B, W1, AR(2));
		ALU(ATHRILL_JIT_MUL, W0, W0, W1);
	}
	else {
		ALU(ATHRILL_JIT_MUL, W0, AR(1), AR(2));
	}
	ALU(ATHRILL_JIT_SHR, W0, W0, IMM(32));
	MOV(AR(0), W0);
}

/* The zero check precedes even the native counter. A signed -1 never reaches the host divide. */
static void divide(Emit *e, uint32 op)
{
	if ((op == ATHRILL_JIT_DIVS) || (op == ATHRILL_JIT_REMS)) {
		AthrillJitLabel *normal = athrill_jit_label_new(B);
		AthrillJitLabel *done = athrill_jit_label_new(B);

		JUMP_IF(ATHRILL_JIT_NE, AR(2), IMM(-1), normal);
		if (op == ATHRILL_JIT_DIVS) {
			ALU(ATHRILL_JIT_SUB, AR(0), IMM(0), AR(1));
		}
		else {
			MOV(AR(0), IMM(0));
		}
		athrill_jit_jump(B, done);
		athrill_jit_label_place(B, normal);
		binary(e, op);
		athrill_jit_label_place(B, done);
		return;
	}
	binary(e, op);
}

static void lookup(Emit *e, uint8 size, std_bool store)
{
	AthrillJitTable table = {
		.entries = store ? offsetof(XtensaJitCtx, write) : offsetof(XtensaJitCtx, read),
		.address_shift = 12U - XTENSA_JIT_ENTRY_SHIFT,
		.offset_mask = (XTENSA_JIT_PAGES - 1U) * sizeof(XtensaJitPage),
		.tag = offsetof(XtensaJitPage, tag),
		.bias = offsetof(XtensaJitPage, bias),
		.compared = ~(uint64)XTENSA_PAGE_MASK,
		.maximum = XTENSA_PAGE_SIZE - size,
	};

	e->miss = athrill_jit_label_new(B);
	athrill_jit_look_up(B, W1, W0, &table, e->miss);
}

static void access_memory(Emit *e, uint8 size, std_bool store, Operand value, Operand offset, std_bool update)
{
	/* Wrap at 32 bits before adding the host bias. Keep the old address
	 * until the access succeeds, including when the base is the destination. */
	if (update) {
		MOV(W0, AR(1));
	}
	else {
		ALU(ATHRILL_JIT_ADD, T0, AR(1), offset);
		MOV(W0, T0);
	}
	lookup(e, size, store);
	if (store) {
		athrill_jit_store_host(B, value, W0, W1, size);
	}
	else {
		athrill_jit_load_host(B, W1, W0, W1, size, ID == XTENSA_L16SI);
		MOV(value, W1);
	}
	if (update) {
		ALU(ATHRILL_JIT_ADD, AR(1), T0, offset);
	}
}

static void load(Emit *e, uint32 size)
{
	access_memory(e, size, FALSE, AR(0), IMM(VALUE(2)), FALSE);
}

static void store(Emit *e, uint32 size)
{
	access_memory(e, size, TRUE, AR(0), IMM(VALUE(2)), FALSE);
}

static void literal(Emit *e, uint32 op)
{
	uint8 *memory = xtensa_jit_host(e->core->core_id, VALUE(1), 4U);

	(void)op;
	if (memory == NULL) {
		e->slow = athrill_jit_label_new(B);
		athrill_jit_jump(B, e->slow);
		return;
	}
	MOV(AR(0), athrill_jit_abs(memory, 4U));
}

static void fpu_memory(Emit *e, uint32 store)
{
	Operand value = athrill_jit_ctx(offsetof(TargetCoreType, reg.fr) + VALUE(0) * sizeof(uint32), 4U);
	std_bool indexed = ID == XTENSA_LSX || ID == XTENSA_LSXP || ID == XTENSA_SSX || ID == XTENSA_SSXP;
	std_bool update = ID == XTENSA_LSIP || ID == XTENSA_LSXP || ID == XTENSA_SSIP || ID == XTENSA_SSXP;

	e->slow = athrill_jit_label_new(B);
	ALU(ATHRILL_JIT_AND, T1, JIT_REG(cpenable), IMM(XTENSA_CPENABLE_FPU));
	JUMP_IF(ATHRILL_JIT_EQ, T1, IMM(0), e->slow);
	access_memory(e, 4U, store, value, indexed ? AR(2) : IMM(VALUE(2)), update);
}

/* Put the mode above the full pc, leaving the low bit clear even for odd pcs. */
uint64 xtensa_jit_tag(uint32 pc, uint32 key)
{
	return ((uint64)key << 33) | ((uint64)pc << 1);
}

static void direct(Emit *e, uint32 pc, uint32 key)
{
	MOV(JIT_REG(pc), IMM(pc));
	athrill_jit_chain_exit(B, JIT_CTX(slot), xtensa_jit_tag(pc, key));
}

void xtensa_jit_direct(Emit *e, uint32 pc)
{
	direct(e, pc, e->key);
}

static void branch(Emit *e, uint32 cond)
{
	const XtensaInstruction *instruction = e->instruction;
	const XtensaOperandLayout *layout = &xtensa_operand_layouts[xtensa_instructions[ID].first_operand];
	AthrillJitLabel *skip = athrill_jit_label_new(B);
	Operand left = AR(0);
	Operand right = IMM(0);

	if (instruction->operand_count == 3U) {
		right = layout[1].kind == XTENSA_OPERAND_AR ? AR(1) : IMM(VALUE(1));
	}
	switch (ID) {
	case XTENSA_BALL:
	case XTENSA_BNALL:
		ALU(ATHRILL_JIT_XOR, T0, left, IMM(-1));
		left = T0;
		/* fall through */
	case XTENSA_BANY:
	case XTENSA_BNONE:
		ALU(ATHRILL_JIT_AND, T0, left, right);
		left = T0;
		right = IMM(0);
		break;
	case XTENSA_BBC:
	case XTENSA_BBS:
	case XTENSA_BBCI:
	case XTENSA_BBSI:
		ALU(ATHRILL_JIT_SHR, T0, left, right);
		ALU(ATHRILL_JIT_AND, T0, T0, IMM(1));
		left = T0;
		right = IMM(0);
		break;
	default:
		break;
	}
	JUMP_IF(cond, left, right, skip);
	xtensa_jit_direct(e, VALUE(instruction->operand_count - 1U));
	athrill_jit_label_place(B, skip);
}

static void jump(Emit *e, uint32 op)
{
	(void)op;
	if (ID == XTENSA_CALL0) {
		MOV(ar(e, 0U), IMM(e->following));
	}
	xtensa_jit_direct(e, VALUE(0));
}

static void chain_indirect(Emit *e, uint32 key)
{
	ALU(ATHRILL_JIT_SHL, W0, JIT_REG(pc), IMM(1));
	ALU(ATHRILL_JIT_OR, W0, W0, IMM(xtensa_jit_tag(0U, key)));
	athrill_jit_chain_indirect(B, W0);
	MOV(JIT_CTX(indirect), IMM(1));
	athrill_jit_exit(B);
}

static void indirect(Emit *e, uint32 op)
{
	Operand target = (ID == XTENSA_RET || ID == XTENSA_RET_N) ? ar(e, 0U) : AR(0);

	(void)op;
	MOV(JIT_REG(pc), target);
	if (ID == XTENSA_CALLX0) {
		MOV(ar(e, 0U), IMM(e->following));
	}
	chain_indirect(e, e->key);
}

/* LEND was marked when the block was built. A skipped loop keeps the old count. */
static void loop(Emit *e, uint32 skip)
{
	AthrillJitLabel *skipped = NULL;

	MOV(JIT_REG(lbeg), IMM(e->following));
	MOV(JIT_REG(lend), IMM(VALUE(1)));
	if (ID != XTENSA_LOOP) {
		skipped = athrill_jit_label_new(B);
		JUMP_IF(skip, AR(0), IMM(0), skipped);
	}
	ALU(ATHRILL_JIT_SUB, JIT_REG(lcount), AR(0), IMM(1));
	xtensa_jit_direct(e, e->following);
	if (skipped != NULL) {
		athrill_jit_label_place(B, skipped);
		xtensa_jit_direct(e, VALUE(1));
	}
}

static void window_call(Emit *e, uint32 steps)
{
	std_bool indexed = ID == XTENSA_CALLX4 || ID == XTENSA_CALLX8 || ID == XTENSA_CALLX12;
	uint32 address = (e->following & 0x3fffffffU) | (steps << 30);

	if (indexed) {
		MOV(JIT_REG(pc), AR(0));
	}
	MOV(ar(e, steps * XTENSA_WINDOW_UNIT), IMM(address));
	ALU(ATHRILL_JIT_AND, T0, JIT_REG(ps), IMM(~XTENSA_PS_CALLINC));
	ALU(ATHRILL_JIT_OR, JIT_REG(ps), T0, IMM(steps << XTENSA_PS_CALLINC_SHIFT));
	if (indexed) {
		chain_indirect(e, e->key);
	}
	else {
		xtensa_jit_direct(e, VALUE(0));
	}
}

#define WINDOW_FREE athrill_jit_ctx(offsetof(TargetCoreType, window_free), 4U)
#define WINDOW_MODE (XTENSA_PS_WOE | XTENSA_PS_EXCM)

static uint32 before(uint32 base, uint32 steps)
{
	return (base + XTENSA_WINDOW_STEPS - steps) % XTENSA_WINDOW_STEPS;
}

/* Each clear prefix of the next three bits adds one free step. */
static void update_window(Emit *e, uint32 base)
{
	uint32 mask = 0U;
	uint32 i;

	MOV(T1, JIT_REG(window_start));
	for (i = 1U; i <= 3U; i++) {
		mask |= 1U << ((base + i) % XTENSA_WINDOW_STEPS);
		ALU(ATHRILL_JIT_AND, T0, T1, IMM(mask));
		athrill_jit_set_if(B, ATHRILL_JIT_EQ, T0, T0, IMM(0));
		if (i == 1U) {
			MOV(WINDOW_FREE, T0);
		}
		else {
			ALU(ATHRILL_JIT_ADD, WINDOW_FREE, WINDOW_FREE, T0);
		}
	}
}

static void entry(Emit *e, uint32 op)
{
	uint32 callinc = e->core->reg.ps & XTENSA_PS_CALLINC;
	uint32 steps = callinc >> XTENSA_PS_CALLINC_SHIFT;
	uint32 base = (e->core->reg.window_base + steps) % XTENSA_WINDOW_STEPS;

	(void)op;
	e->slow = athrill_jit_label_new(B);
	ALU(ATHRILL_JIT_AND, T0, JIT_REG(ps), IMM(WINDOW_MODE | XTENSA_PS_CALLINC));
	JUMP_IF(ATHRILL_JIT_NE, T0, IMM(XTENSA_PS_WOE | callinc), e->slow);
	JUMP_IF(ATHRILL_JIT_LTU, WINDOW_FREE, IMM(steps), e->slow);
	count_native(e);
	ALU(ATHRILL_JIT_SUB, T0, AR(0), IMM(VALUE(1)));
	MOV(JIT_REG(window_base), IMM(base));
	ALU(ATHRILL_JIT_OR, JIT_REG(window_start), JIT_REG(window_start), IMM(1U << base));
	MOV(ar(e, VALUE(0) + steps * XTENSA_WINDOW_UNIT), T0);
	update_window(e, base);
	fallthrough(e, base | (e->key & XTENSA_JIT_SHORT));
}

static void retw(Emit *e, uint32 op)
{
	uint32 old = e->core->reg.window_base;
	uint32 mask = 0U;
	uint32 steps;

	(void)op;
	e->slow = athrill_jit_label_new(B);
	ALU(ATHRILL_JIT_AND, T0, JIT_REG(ps), IMM(WINDOW_MODE));
	JUMP_IF(ATHRILL_JIT_NE, T0, IMM(XTENSA_PS_WOE), e->slow);
	ALU(ATHRILL_JIT_SHR, T0, ar(e, 0U), IMM(30));
	JUMP_IF(ATHRILL_JIT_EQ, T0, IMM(0), e->slow);
	for (steps = 1U; steps <= 3U; steps++) {
		uint32 base = before(old, steps);
		AthrillJitLabel *next = NULL;

		if (steps < 3U) {
			next = athrill_jit_label_new(B);
			JUMP_IF(ATHRILL_JIT_NE, T0, IMM(steps), next);
		}
		/* The nearest caller must be exactly this far back. */
		mask |= 1U << base;
		ALU(ATHRILL_JIT_AND, T1, JIT_REG(window_start), IMM(mask));
		JUMP_IF(ATHRILL_JIT_NE, T1, IMM(1U << base), e->slow);
		count_native(e);
		ALU(ATHRILL_JIT_AND, JIT_REG(window_start), JIT_REG(window_start), IMM(~(1U << old)));
		MOV(JIT_REG(window_base), IMM(base));
		update_window(e, base);
		ALU(ATHRILL_JIT_AND, T0, ar(e, 0U), IMM(0x3fffffffU));
		ALU(ATHRILL_JIT_OR, JIT_REG(pc), T0, IMM(e->pc & 0xc0000000U));
		chain_indirect(e, base | (e->key & XTENSA_JIT_SHORT));
		if (next != NULL) {
			athrill_jit_label_place(B, next);
		}
	}
}

static void movsp(Emit *e, uint32 op)
{
	uint32 base = e->core->reg.window_base;
	uint32 mask = (1U << before(base, 1U)) | (1U << before(base, 2U)) | (1U << before(base, 3U));
	AthrillJitLabel *move = athrill_jit_label_new(B);

	(void)op;
	e->slow = athrill_jit_label_new(B);
	ALU(ATHRILL_JIT_AND, T0, JIT_REG(window_start), IMM(mask));
	JUMP_IF(ATHRILL_JIT_NE, T0, IMM(0), move);
	ALU(ATHRILL_JIT_AND, T0, JIT_REG(ps), IMM(WINDOW_MODE));
	JUMP_IF(ATHRILL_JIT_EQ, T0, IMM(XTENSA_PS_WOE), e->slow);
	athrill_jit_label_place(B, move);
	count_native(e);
	MOV(AR(0), AR(1));
}

static void set_less(Emit *e, uint32 cond)
{
	athrill_jit_set_if(B, cond, AR(0), AR(1), AR(2));
}

static void nop(Emit *e, uint32 op)
{
	(void)e;
	(void)op;
}

static void special(Emit *e, uint32 op)
{
	Operand sar = JIT_REG(sar);

	(void)op;
	if (ID == XTENSA_RSR) {
		if (VALUE(1) == XTENSA_SR_CCOUNT) {
			ALU(ATHRILL_JIT_ADD, T0, JIT_CTX(first_cycle), athrill_jit_done());
			ALU(ATHRILL_JIT_ADD, AR(0), T0, JIT_REG(ccount_offset));
		}
		else {
			MOV(AR(0), sar);
		}
		return;
	}
	ALU(ATHRILL_JIT_AND, T0, AR(0), IMM(0x3f));
	if (ID == XTENSA_XSR) {
		MOV(AR(0), sar);
	}
	MOV(sar, T0);
}

/* For a conditional instruction the condition here is the one that skips the write or branch. */
static const Native native[XTENSA_INSTRUCTION_NUM] = {
	/* xtensa_integer.c */
	[XTENSA_ADD] = { binary, ATHRILL_JIT_ADD },
	[XTENSA_ADD_N] = { binary, ATHRILL_JIT_ADD },
	[XTENSA_ADDX2] = { scaled, 1 },
	[XTENSA_ADDX4] = { scaled, 2 },
	[XTENSA_ADDX8] = { scaled, 3 },
	[XTENSA_SUB] = { binary, ATHRILL_JIT_SUB },
	[XTENSA_SUBX2] = { scaled, 1 },
	[XTENSA_SUBX4] = { scaled, 2 },
	[XTENSA_SUBX8] = { scaled, 3 },
	[XTENSA_ADDI] = { immediate, ATHRILL_JIT_ADD },
	[XTENSA_ADDI_N] = { immediate, ATHRILL_JIT_ADD },
	[XTENSA_ADDMI] = { immediate, ATHRILL_JIT_ADD },
	[XTENSA_NEG] = { negate, 0 },
	[XTENSA_ABS] = { negate, 0 },
	[XTENSA_AND] = { binary, ATHRILL_JIT_AND },
	[XTENSA_OR] = { binary, ATHRILL_JIT_OR },
	[XTENSA_XOR] = { binary, ATHRILL_JIT_XOR },
	[XTENSA_MIN] = { min_max, ATHRILL_JIT_LTS },
	[XTENSA_MAX] = { min_max, ATHRILL_JIT_GTS },
	[XTENSA_MINU] = { min_max, ATHRILL_JIT_LTU },
	[XTENSA_MAXU] = { min_max, ATHRILL_JIT_GTU },
	[XTENSA_MOVI] = { move, 0 },
	[XTENSA_MOVI_N] = { move, 0 },
	[XTENSA_MOV_N] = { move, 0 },
	[XTENSA_MOVEQZ] = { move_if, ATHRILL_JIT_NE },
	[XTENSA_MOVNEZ] = { move_if, ATHRILL_JIT_EQ },
	[XTENSA_MOVLTZ] = { move_if, ATHRILL_JIT_GES },
	[XTENSA_MOVGEZ] = { move_if, ATHRILL_JIT_LTS },
	[XTENSA_EXTUI] = { extui, 0 },
	[XTENSA_SALT] = { set_less, ATHRILL_JIT_LTS },
	[XTENSA_SALTU] = { set_less, ATHRILL_JIT_LTU },
	[XTENSA_SEXT] = { sext, 0 },
	[XTENSA_CLAMPS] = { clamps, 0 },
	[XTENSA_NSAU] = { nsau, 0 },
	[XTENSA_SRC] = { shift_pair, ATHRILL_JIT_SHR },
	[XTENSA_SLL] = { shift_pair, ATHRILL_JIT_SHR },
	[XTENSA_SRL] = { shift_pair, ATHRILL_JIT_SHR },
	[XTENSA_SRA] = { shift_pair, ATHRILL_JIT_SHR },
	[XTENSA_SLLI] = { immediate, ATHRILL_JIT_SHL },
	[XTENSA_SRLI] = { immediate, ATHRILL_JIT_SHR },
	[XTENSA_SRAI] = { immediate, ATHRILL_JIT_SAR },
	[XTENSA_SSR] = { shift_amount, 0 },
	[XTENSA_SSL] = { shift_amount, 0 },
	[XTENSA_SSA8L] = { shift_amount, 0 },
	[XTENSA_SSAI] = { shift_amount, 0 },
	[XTENSA_MUL16S] = { multiply16, 0 },
	[XTENSA_MUL16U] = { multiply16, 0 },
	[XTENSA_MULL] = { binary, ATHRILL_JIT_MUL },
	[XTENSA_MULUH] = { multiply_high, 0 },
	[XTENSA_MULSH] = { multiply_high, 0 },
	[XTENSA_QUOU] = { divide, ATHRILL_JIT_DIVU },
	[XTENSA_REMU] = { divide, ATHRILL_JIT_REMU },
	[XTENSA_QUOS] = { divide, ATHRILL_JIT_DIVS },
	[XTENSA_REMS] = { divide, ATHRILL_JIT_REMS },

	/* xtensa_load_store.c */
	[XTENSA_L8UI] = { load, 1 },
	[XTENSA_L16SI] = { load, 2 },
	[XTENSA_L16UI] = { load, 2 },
	[XTENSA_L32I] = { load, 4 },
	[XTENSA_L32AI] = { load, 4 },
	[XTENSA_L32I_N] = { load, 4 },
	[XTENSA_L32R] = { literal, 0 },
	[XTENSA_S8I] = { store, 1 },
	[XTENSA_S16I] = { store, 2 },
	[XTENSA_S32I] = { store, 4 },
	[XTENSA_S32I_N] = { store, 4 },
	[XTENSA_S32NB] = { store, 4 },
	[XTENSA_S32RI] = { store, 4 },

	/* xtensa_branch.c */
	[XTENSA_BEQZ] = { branch, ATHRILL_JIT_NE },
	[XTENSA_BEQZ_N] = { branch, ATHRILL_JIT_NE },
	[XTENSA_BNEZ] = { branch, ATHRILL_JIT_EQ },
	[XTENSA_BNEZ_N] = { branch, ATHRILL_JIT_EQ },
	[XTENSA_BLTZ] = { branch, ATHRILL_JIT_GES },
	[XTENSA_BGEZ] = { branch, ATHRILL_JIT_LTS },
	[XTENSA_BEQ] = { branch, ATHRILL_JIT_NE },
	[XTENSA_BNE] = { branch, ATHRILL_JIT_EQ },
	[XTENSA_BLT] = { branch, ATHRILL_JIT_GES },
	[XTENSA_BGE] = { branch, ATHRILL_JIT_LTS },
	[XTENSA_BLTU] = { branch, ATHRILL_JIT_GEU },
	[XTENSA_BGEU] = { branch, ATHRILL_JIT_LTU },
	[XTENSA_BEQI] = { branch, ATHRILL_JIT_NE },
	[XTENSA_BNEI] = { branch, ATHRILL_JIT_EQ },
	[XTENSA_BLTI] = { branch, ATHRILL_JIT_GES },
	[XTENSA_BGEI] = { branch, ATHRILL_JIT_LTS },
	[XTENSA_BLTUI] = { branch, ATHRILL_JIT_GEU },
	[XTENSA_BGEUI] = { branch, ATHRILL_JIT_LTU },
	[XTENSA_BANY] = { branch, ATHRILL_JIT_EQ },
	[XTENSA_BNONE] = { branch, ATHRILL_JIT_NE },
	[XTENSA_BALL] = { branch, ATHRILL_JIT_NE },
	[XTENSA_BNALL] = { branch, ATHRILL_JIT_EQ },
	[XTENSA_BBC] = { branch, ATHRILL_JIT_NE },
	[XTENSA_BBS] = { branch, ATHRILL_JIT_EQ },
	[XTENSA_BBCI] = { branch, ATHRILL_JIT_NE },
	[XTENSA_BBSI] = { branch, ATHRILL_JIT_EQ },
	[XTENSA_J] = { jump, 0 },
	[XTENSA_JX] = { indirect, 0 },
	[XTENSA_CALL0] = { jump, 0 },
	[XTENSA_CALLX0] = { indirect, 0 },
	[XTENSA_RET] = { indirect, 0 },
	[XTENSA_RET_N] = { indirect, 0 },
	[XTENSA_LOOP] = { loop, 0 },
	[XTENSA_LOOPNEZ] = { loop, ATHRILL_JIT_EQ },
	[XTENSA_LOOPGTZ] = { loop, ATHRILL_JIT_LES },

	/* xtensa_window.c */
	[XTENSA_CALL4] = { window_call, 1 },
	[XTENSA_CALL8] = { window_call, 2 },
	[XTENSA_CALL12] = { window_call, 3 },
	[XTENSA_CALLX4] = { window_call, 1 },
	[XTENSA_CALLX8] = { window_call, 2 },
	[XTENSA_CALLX12] = { window_call, 3 },
	[XTENSA_ENTRY] = { entry, 0 },
	[XTENSA_RETW] = { retw, 0 },
	[XTENSA_RETW_N] = { retw, 0 },
	[XTENSA_MOVSP] = { movsp, 0 },

	/* xtensa_system.c */
	[XTENSA_NOP] = { nop, 0 },
	[XTENSA_DSYNC] = { nop, 0 },
	[XTENSA_ESYNC] = { nop, 0 },
	[XTENSA_EXCW] = { nop, 0 },
	[XTENSA_EXTW] = { nop, 0 },
	[XTENSA_ISYNC] = { nop, 0 },
	[XTENSA_MEMW] = { nop, 0 },
	[XTENSA_NOP_N] = { nop, 0 },
	[XTENSA_RSYNC] = { nop, 0 },
	[XTENSA_IDTLB] = { nop, 0 },
	[XTENSA_IITLB] = { nop, 0 },
	[XTENSA_WER] = { nop, 0 },
	[XTENSA_RSR] = { special, 0 },
	[XTENSA_WSR] = { special, 0 },
	[XTENSA_XSR] = { special, 0 },

	/* xtensa_fpu.c */
	[XTENSA_LSI] = { fpu_memory, FALSE },
	[XTENSA_LSIP] = { fpu_memory, FALSE },
	[XTENSA_LSX] = { fpu_memory, FALSE },
	[XTENSA_LSXP] = { fpu_memory, FALSE },
	[XTENSA_SSI] = { fpu_memory, TRUE },
	[XTENSA_SSIP] = { fpu_memory, TRUE },
	[XTENSA_SSX] = { fpu_memory, TRUE },
	[XTENSA_SSXP] = { fpu_memory, TRUE },
};

std_bool xtensa_jit_loop(uint32 id)
{
	return native[id].emit == loop;
}

std_bool xtensa_jit_branch(uint32 id)
{
	return native[id].emit == branch || id == XTENSA_BF || id == XTENSA_BT;
}

std_bool xtensa_jit_ends(const XtensaInstruction *instruction)
{
	uint32 id = instruction->id;
	Emitter emit = native[id].emit;

	if (emit == jump || emit == indirect || emit == loop || emit == window_call || emit == entry || emit == retw) {
		return TRUE;
	}
	switch (id) {
	case XTENSA_RFWO:
	case XTENSA_RFWU:
	case XTENSA_ROTW:
	case XTENSA_RFDE:
	case XTENSA_RFE:
	case XTENSA_RFI:
	case XTENSA_RSIL:
	case XTENSA_WAITI:
	case XTENSA_ILL:
	case XTENSA_ILL_N:
	case XTENSA_SYSCALL:
	case XTENSA_WSR:
	case XTENSA_XSR:
		return !xtensa_jit_native(instruction);
	default:
		return FALSE;
	}
}

std_bool xtensa_jit_native(const XtensaInstruction *instruction)
{
	if (native[instruction->id].emit == special) {
		return instruction->operand[1] == XTENSA_SR_SAR
			|| (instruction->id == XTENSA_RSR && instruction->operand[1] == XTENSA_SR_CCOUNT);
	}
	return native[instruction->id].emit != NULL;
}

std_bool xtensa_jit_memory(uint32 id)
{
	Emitter emit = native[id].emit;

	return emit == load || emit == store || emit == fpu_memory || emit == literal;
}

static void count_native(Emit *e)
{
	Operand count = athrill_jit_core(offsetof(XtensaJitCtx, by_id) + ID * sizeof(uint64), 8U);

	if (e->count_native) {
		ALU(ATHRILL_JIT_ADD, count, count, IMM(1));
		ALU(ATHRILL_JIT_ADD, JIT_CTX(native), JIT_CTX(native), IMM(1));
	}
	athrill_jit_count(B, 1U);
}

std_bool xtensa_jit_emit(Emit *e)
{
	Native path = native[ID];

	if (!xtensa_jit_native(e->instruction)) {
		return FALSE;
	}
	if (ID == XTENSA_ENTRY && (!e->first || (uint32)VALUE(0) >= XTENSA_WINDOW_UNIT)) {
		return FALSE;
	}
	if (e->marked && (path.emit == loop || (path.emit == branch
		&& (uint32)VALUE(e->instruction->operand_count - 1U) == e->following))) {
		return FALSE;
	}
	if (path.emit == entry || path.emit == retw || path.emit == movsp) {
		path.emit(e, path.op);
		return TRUE;
	}
	if (xtensa_jit_memory(ID)) {
		std_bool writing = path.emit == store || (path.emit == fpu_memory && path.op);

		path.emit(e, path.op);
		if (e->count_native) {
			Operand count = writing ? JIT_CTX(stores) : JIT_CTX(loads);

			ALU(ATHRILL_JIT_ADD, count, count, IMM(1));
		}
		count_native(e);
		return TRUE;
	}
	if (path.emit == divide) {
		e->slow = athrill_jit_label_new(B);
		JUMP_IF(ATHRILL_JIT_EQ, AR(2), IMM(0), e->slow);
	}
	if (ID == XTENSA_RSR && VALUE(1) == XTENSA_SR_CCOUNT) {
		/* CCOUNT reads the cycle before this instruction is counted. */
		path.emit(e, path.op);
		count_native(e);
	}
	else {
		count_native(e);
		path.emit(e, path.op);
	}
	return TRUE;
}

static void repeat(Emit *e, uint32 key)
{
	uint32 begin = e->core->reg.lbeg;

	MOV(JIT_REG(pc), JIT_REG(lbeg));
	athrill_jit_exit_if(B, ATHRILL_JIT_NE, JIT_REG(lbeg), IMM(begin));
	direct(e, begin, key);
}

void xtensa_jit_repeat(Emit *e)
{
	repeat(e, e->key);
}

static void fallthrough(Emit *e, uint32 key)
{
	if (e->marked && !(key & XTENSA_PS_EXCM)) {
		AthrillJitLabel *next = athrill_jit_label_new(B);

		JUMP_IF(ATHRILL_JIT_NE, JIT_REG(lend), IMM(e->following), next);
		JUMP_IF(ATHRILL_JIT_EQ, JIT_REG(lcount), IMM(0), next);
		ALU(ATHRILL_JIT_SUB, JIT_REG(lcount), JIT_REG(lcount), IMM(1));
		repeat(e, key);
		athrill_jit_label_place(B, next);
	}
	direct(e, e->following, key);
}

void xtensa_jit_fallthrough(Emit *e)
{
	fallthrough(e, e->key);
}
