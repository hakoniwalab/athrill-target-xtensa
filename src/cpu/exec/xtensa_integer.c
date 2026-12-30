/*
 * Arithmetic, logic, shifts, multiplication and division of the address
 * registers. The result is always the first operand.
 */
#include "xtensa_execute.h"

/* An instruction that only has a result */
#define RESULT(id, value) \
XTENSA_EXECUTE(id) \
{ \
	uint32 result = (uint32)(value); \
	AR(0) = result; \
	return STD_E_OK; \
}

/* An instruction that writes its result only sometimes */
#define RESULT_IF(id, condition, value) \
XTENSA_EXECUTE(id) \
{ \
	if (condition) { \
		uint32 result = (uint32)(value); \
		AR(0) = result; \
	} \
	return STD_E_OK; \
}

RESULT(ADD, AR(1) + AR(2))
RESULT(ADDX2, (AR(1) << 1) + AR(2))
RESULT(ADDX4, (AR(1) << 2) + AR(2))
RESULT(ADDX8, (AR(1) << 3) + AR(2))
RESULT(SUB, AR(1) - AR(2))
RESULT(SUBX2, (AR(1) << 1) - AR(2))
RESULT(SUBX4, (AR(1) << 2) - AR(2))
RESULT(SUBX8, (AR(1) << 3) - AR(2))
RESULT(ADDI, AR(1) + UNSIGNED_VALUE(2))
RESULT(NEG, 0U - AR(1))
RESULT(ABS, (SIGNED_AR(1) < 0) ? (0U - AR(1)) : AR(1))
RESULT(AND, AR(1) & AR(2))
RESULT(OR, AR(1) | AR(2))
RESULT(XOR, AR(1) ^ AR(2))
RESULT(MIN, (SIGNED_AR(1) < SIGNED_AR(2)) ? AR(1) : AR(2))
RESULT(MAX, (SIGNED_AR(1) > SIGNED_AR(2)) ? AR(1) : AR(2))
RESULT(MINU, (AR(1) < AR(2)) ? AR(1) : AR(2))
RESULT(MAXU, (AR(1) > AR(2)) ? AR(1) : AR(2))
RESULT(SALT, (SIGNED_AR(1) < SIGNED_AR(2)) ? 1U : 0U)
RESULT(SALTU, (AR(1) < AR(2)) ? 1U : 0U)

RESULT(MOVI, VALUE(1))
RESULT(MOV_N, AR(1))
RESULT_IF(MOVEQZ, AR(2) == 0U, AR(1))
RESULT_IF(MOVNEZ, AR(2) != 0U, AR(1))
RESULT_IF(MOVLTZ, SIGNED_AR(2) < 0, AR(1))
RESULT_IF(MOVGEZ, SIGNED_AR(2) >= 0, AR(1))

/* extui ar, at, first bit, number of bits */
RESULT(EXTUI, (AR(1) >> VALUE(2)) & ((1U << VALUE(3)) - 1U))

static sint32 sign_extend(uint32 value, uint32 sign_bit)
{
	uint32 unused = 31U - sign_bit;

	return (sint32)(value << unused) >> unused;
}

RESULT(SEXT, sign_extend(AR(1), UNSIGNED_VALUE(2)))

static sint32 clamp(sint32 value, uint32 bits)
{
	sint32 highest = (sint32)((1U << bits) - 1U);
	sint32 lowest = -highest - 1;

	if (value > highest) {
		return highest;
	}
	return (value < lowest) ? lowest : value;
}

RESULT(CLAMPS, clamp(SIGNED_AR(1), UNSIGNED_VALUE(2)))

/* Bits above the highest one; 32: there is none */
static uint32 leading_zeros(uint32 value)
{
	uint32 count = 0U;

	while ((count < 32U) && ((value & (0x80000000U >> count)) == 0U)) {
		count++;
	}
	return count;
}

RESULT(NSAU, leading_zeros(AR(1)))
RESULT(NSA, leading_zeros((SIGNED_AR(1) < 0) ? ~AR(1) : AR(1)) - 1U)

/*
 * Shifts by SAR, which is 0 to 63: 64 bits move right, and the low half is
 * the result. A shift to the left has the register in the upper half.
 */
static uint32 shift_pair(const TargetCoreType *core, uint32 high, uint32 low)
{
	return (uint32)((((uint64)high << 32) | low) >> core->reg.sar);
}

RESULT(SRC, shift_pair(core, AR(1), AR(2)))
RESULT(SLL, shift_pair(core, AR(1), 0U))
RESULT(SRL, shift_pair(core, 0U, AR(1)))
RESULT(SRA, shift_pair(core, (SIGNED_AR(1) < 0) ? 0xffffffffU : 0U, AR(1)))
RESULT(SLLI, AR(1) << VALUE(2))
RESULT(SRLI, AR(1) >> VALUE(2))
RESULT(SRAI, SIGNED_AR(1) >> VALUE(2))

#define SHIFT_AMOUNT(id, value) \
XTENSA_EXECUTE(id) \
{ \
	core->reg.sar = (value); \
	return STD_E_OK; \
}

SHIFT_AMOUNT(SSR, AR(0) & 31U)
SHIFT_AMOUNT(SSL, 32U - (AR(0) & 31U))
SHIFT_AMOUNT(SSA8L, 8U * (AR(0) & 3U))
SHIFT_AMOUNT(SSA8B, 32U - (8U * (AR(0) & 3U)))
SHIFT_AMOUNT(SSAI, UNSIGNED_VALUE(0))

RESULT(MUL16S, (sint32)(sint16)AR(1) * (sint32)(sint16)AR(2))
RESULT(MUL16U, (AR(1) & 0xffffU) * (AR(2) & 0xffffU))
RESULT(MULL, AR(1) * AR(2))
RESULT(MULUH, ((uint64)AR(1) * AR(2)) >> 32)
RESULT(MULSH, (uint64)((sint64)SIGNED_AR(1) * SIGNED_AR(2)) >> 32)

/* The lowest number divided by -1 is itself, with nothing left. */
static uint32 divide_signed(uint32 dividend, uint32 divisor)
{
	if (divisor == 0xffffffffU) {
		return 0U - dividend;
	}
	return (uint32)((sint32)dividend / (sint32)divisor);
}

static uint32 remainder_signed(uint32 dividend, uint32 divisor)
{
	if (divisor == 0xffffffffU) {
		return 0U;
	}
	return (uint32)((sint32)dividend % (sint32)divisor);
}

#define DIVISION(id, value) \
XTENSA_EXECUTE(id) \
{ \
	uint32 result; \
	if (AR(2) == 0U) { \
		return xtensa_fault(core, "division by zero, and there are no exceptions yet", 0U); \
	} \
	result = (value); \
	AR(0) = result; \
	return STD_E_OK; \
}

DIVISION(QUOU, AR(1) / AR(2))
DIVISION(REMU, AR(1) % AR(2))
DIVISION(QUOS, divide_signed(AR(1), AR(2)))
DIVISION(REMS, remainder_signed(AR(1), AR(2)))
