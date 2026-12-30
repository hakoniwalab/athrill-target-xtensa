/*
 * The single precision coprocessor, number 0: f0 to f15, FCR and FSR. The
 * arithmetic is in xtensa_float.c.
 *
 * Division, square root and their reciprocals are sequences of instructions in
 * GCC's library: a first estimate, steps that improve it, and divn.s that makes
 * the result. The instructions for that are at the end of this file.
 */
#include "xtensa_execute.h"
#include "xtensa_float.h"

#define FR(place) (core->reg.fr[UNSIGNED_VALUE(place)])

/* An instruction of the coprocessor: exception 32 while CPENABLE has it off */
#define FPU_EXECUTE(id) \
static Std_ReturnType enabled_##id(TargetCoreType *core, const XtensaInstruction *instruction); \
XTENSA_EXECUTE(id) \
{ \
	if ((core->reg.cpenable & XTENSA_CPENABLE_FPU) == 0U) { \
		return xtensa_exception(core, XTENSA_CAUSE_COPROCESSOR0); \
	} \
	return enabled_##id(core, instruction); \
} \
static Std_ReturnType enabled_##id(TargetCoreType *core, const XtensaInstruction *instruction)

static FloatOperation operation(const TargetCoreType *core)
{
	FloatOperation started = {(FloatRounding)(core->reg.fcr & XTENSA_FCR_ROUNDING), 0U};

	return started;
}

static void raise_flags(TargetCoreType *core, const FloatOperation *done)
{
	core->reg.fsr |= done->flags;
}

/* FR(0) becomes a result that is rounded as FCR says and may raise flags. */
#define FPU_ARITHMETIC(id, expression) \
FPU_EXECUTE(id) \
{ \
	FloatOperation work = operation(core); \
\
	FR(0) = (expression); \
	raise_flags(core, &work); \
	return STD_E_OK; \
}

FPU_ARITHMETIC(ADD_S, float_add(&work, FR(1), FR(2)))
FPU_ARITHMETIC(SUB_S, float_subtract(&work, FR(1), FR(2)))
FPU_ARITHMETIC(MUL_S, float_multiply(&work, FR(1), FR(2)))
FPU_ARITHMETIC(MADD_S, float_accumulate(&work, FR(0), FR(1), FR(2), FALSE))
FPU_ARITHMETIC(MSUB_S, float_accumulate(&work, FR(0), FR(1), FR(2), TRUE))

/* FR(0) becomes a value without rounding and flags. */
#define FPU_VALUE(id, expression) \
FPU_EXECUTE(id) \
{ \
	FR(0) = (expression); \
	return STD_E_OK; \
}

FPU_VALUE(MOV_S, FR(1))
FPU_VALUE(ABS_S, FR(1) & ~FLOAT_SIGN)
FPU_VALUE(NEG_S, FR(1) ^ FLOAT_SIGN)
FPU_VALUE(WFR, AR(1))

FPU_EXECUTE(RFR)
{
	AR(0) = FR(1);
	return STD_E_OK;
}

/* moveqz.s fr, fs, at and movt.s fr, fs, bt */
#define FPU_MOVE(id, condition) \
FPU_EXECUTE(id) \
{ \
	if (condition) { \
		FR(0) = FR(1); \
	} \
	return STD_E_OK; \
}

#define BOOLEAN ((core->reg.br >> VALUE(2)) & 1U)

FPU_MOVE(MOVEQZ_S, AR(2) == 0U)
FPU_MOVE(MOVNEZ_S, AR(2) != 0U)
FPU_MOVE(MOVLTZ_S, SIGNED_AR(2) < 0)
FPU_MOVE(MOVGEZ_S, SIGNED_AR(2) >= 0)
FPU_MOVE(MOVF_S, BOOLEAN == 0U)
FPU_MOVE(MOVT_S, BOOLEAN != 0U)

/* A comparison, br = fs ? ft. ordered: any NaN is invalid, not only a signaling one. */
static Std_ReturnType compare(TargetCoreType *core, const XtensaInstruction *instruction, uint32 orders, std_bool ordered)
{
	uint32 a = FR(1);
	uint32 b = FR(2);
	FloatOrder order = float_compare(a, b);

	if (float_is_signaling(a) || float_is_signaling(b) || (ordered && (order == FLOAT_UNORDERED))) {
		core->reg.fsr |= FLOAT_INVALID;
	}
	core->reg.br = (core->reg.br & ~(1U << VALUE(0))) | (((orders >> order) & 1U) << VALUE(0));
	return STD_E_OK;
}

#define LESS (1U << FLOAT_LESS)
#define EQUAL (1U << FLOAT_EQUAL)
#define UNORDERED (1U << FLOAT_UNORDERED)

#define FPU_COMPARE(id, orders, ordered) \
FPU_EXECUTE(id) \
{ \
	return compare(core, instruction, (orders), (ordered)); \
}

FPU_COMPARE(UN_S, UNORDERED, FALSE)
FPU_COMPARE(OEQ_S, EQUAL, FALSE)
FPU_COMPARE(UEQ_S, EQUAL | UNORDERED, FALSE)
FPU_COMPARE(OLT_S, LESS, TRUE)
FPU_COMPARE(ULT_S, LESS | UNORDERED, FALSE)
FPU_COMPARE(OLE_S, LESS | EQUAL, TRUE)
FPU_COMPARE(ULE_S, LESS | EQUAL | UNORDERED, FALSE)

/* float.s fr, as, places: the integer divided by 2 to the places */
static uint32 from_integer(FloatOperation *work, uint32 sign, uint32 value, sint32 places)
{
	FloatNumber number = {sign, -places, (sign != 0U) ? (0U - value) : value};

	return float_round(work, number);
}

FPU_ARITHMETIC(FLOAT_S, from_integer(&work, AR(1) & FLOAT_SIGN, AR(1), VALUE(2)))
FPU_ARITHMETIC(UFLOAT_S, from_integer(&work, 0U, AR(1), VALUE(2)))

/* trunc.s ar, fs, places: fs times 2 to the places. What does not fit becomes the nearest that does, a NaN 0. */
static Std_ReturnType to_integer(TargetCoreType *core, const XtensaInstruction *instruction, FloatRounding rounding,
	sint64 smallest, sint64 largest)
{
	FloatOperation work = {rounding, 0U};
	uint32 bits = FR(1);
	FloatNumber number;
	sint64 value;

	if (float_is_nan(bits)) {
		AR(0) = 0U;
		core->reg.fsr |= FLOAT_INVALID;
		return STD_E_OK;
	}
	number = float_number(bits);
	number.exponent += VALUE(2);
	value = float_to_integer(&work, number);
	if ((value < smallest) || (value > largest)) {
		value = (value < smallest) ? smallest : largest;
		work.flags = FLOAT_INVALID;
	}
	AR(0) = (uint32)value;
	raise_flags(core, &work);
	return STD_E_OK;
}

#define FPU_TO_INTEGER(id, rounding, smallest, largest) \
FPU_EXECUTE(id) \
{ \
	return to_integer(core, instruction, (rounding), (smallest), (largest)); \
}

FPU_TO_INTEGER(ROUND_S, FLOAT_NEAREST, -0x80000000LL, 0x7fffffffLL)
FPU_TO_INTEGER(TRUNC_S, FLOAT_TO_ZERO, -0x80000000LL, 0x7fffffffLL)
FPU_TO_INTEGER(FLOOR_S, FLOAT_DOWN, -0x80000000LL, 0x7fffffffLL)
FPU_TO_INTEGER(CEIL_S, FLOAT_UP, -0x80000000LL, 0x7fffffffLL)
FPU_TO_INTEGER(UTRUNC_S, FLOAT_TO_ZERO, 0, 0xffffffffLL)

/* ft, as, offset (an immediate, or a register). moved: as becomes the sum, after its old value was the address. */
static Std_ReturnType access_memory(TargetCoreType *core, const XtensaInstruction *instruction, uint32 offset,
	std_bool moved, std_bool store)
{
	uint32 address = AR(1) + (moved ? 0U : offset);
	uint32 value = FR(0);
	Std_ReturnType err = store ? xtensa_store(core, address, 4U, value) : xtensa_load(core, address, 4U, &value);

	if (err != STD_E_OK) {
		return err;
	}
	FR(0) = value;
	if (moved) {
		AR(1) = address + offset;
	}
	return STD_E_OK;
}

#define FPU_ACCESS(id, offset, moved, store) \
FPU_EXECUTE(id) \
{ \
	return access_memory(core, instruction, (offset), (moved), (store)); \
}

FPU_ACCESS(LSI, UNSIGNED_VALUE(2), FALSE, FALSE)
FPU_ACCESS(LSIP, UNSIGNED_VALUE(2), TRUE, FALSE)
FPU_ACCESS(LSX, AR(2), FALSE, FALSE)
FPU_ACCESS(LSXP, AR(2), TRUE, FALSE)
FPU_ACCESS(SSI, UNSIGNED_VALUE(2), FALSE, TRUE)
FPU_ACCESS(SSIP, UNSIGNED_VALUE(2), TRUE, TRUE)
FPU_ACCESS(SSX, AR(2), FALSE, TRUE)
FPU_ACCESS(SSXP, AR(2), TRUE, TRUE)

/*
 * The sequences for a / b and for the square root work on numbers from 1 to
 * below 4: nexp01.s takes an even power of 2 away. mkdadj.s and mksadj.s make a
 * word that has what is missing at the end, 2 to the power of
 *
 *   scale = 32 * high + low, low from 0 to 31
 *
 * or, with high = 12, that the result is a zero, an infinity or a NaN, and low
 * says which. addexp.s adds 8 * low to the exponent of the factor of divn.s,
 * addexpm.s adds 8 * high to the exponent of its sum. As both are near 1, divn.s
 * finds the two numbers there and rounds once, with the right exponent.
 */
#define SCALE_LOW_NUM 32
#define SCALE_SPECIAL 12

typedef enum {
	SPECIAL_ZERO = 0, SPECIAL_INFINITY = 2, SPECIAL_NAN = 4
} SpecialResult;	/* plus 1 with a sign */

#define EXPONENT(bits) (((bits) >> 23) & 0xffU)
#define WITH_EXPONENT(bits, exponent) (((bits) & ~FLOAT_INFINITY) | (((uint32)(exponent) & 0xffU) << 23))

/* A value from 1 to below 4 with the bits of the fraction, and the even power of 2 that is taken away. */
static uint32 to_one(uint32 bits, sint32 *power)
{
	uint32 exponent = EXPONENT(bits);
	uint32 fraction = bits & FLOAT_FRACTION;
	sint32 whole = (sint32)exponent - FLOAT_BIAS;

	if ((exponent == 0U) && (fraction != 0U)) {
		sint32 places = 23 - float_highest_bit(fraction);

		fraction = (fraction << places) & FLOAT_FRACTION;
		whole = 1 - FLOAT_BIAS - places;
	}
	else if (exponent == 0U) {
		whole = 0;
	}
	*power = whole - (whole & 1);
	return (bits & FLOAT_SIGN) | ((uint32)(FLOAT_BIAS + (whole & 1)) << 23) | fraction;
}

static uint32 adjustment(sint32 high, sint32 low)
{
	return ((uint32)((FLOAT_BIAS + (8 * low)) & 0xff) << 23) | ((uint32)((FLOAT_BIAS + (8 * high)) & 0xff) << 14);
}

static uint32 special_adjustment(SpecialResult result, uint32 sign)
{
	return adjustment(SCALE_SPECIAL, (sint32)result + ((sign != 0U) ? 1 : 0));
}

static uint32 scale_adjustment(sint32 scale)
{
	sint32 low = scale & (SCALE_LOW_NUM - 1);

	return adjustment((scale - low) / SCALE_LOW_NUM, low);
}

/* for a / b */
static uint32 division_adjustment(FloatOperation *work, uint32 a, uint32 b)
{
	uint32 sign = (a ^ b) & FLOAT_SIGN;
	sint32 power_a;
	sint32 power_b;

	if (float_is_nan(a) || float_is_nan(b)) {
		if (float_is_signaling(a) || float_is_signaling(b)) {
			work->flags = FLOAT_INVALID;
		}
		return special_adjustment(SPECIAL_NAN, sign);
	}
	if ((float_is_zero(a) && float_is_zero(b)) || (float_is_infinite(a) && float_is_infinite(b))) {
		work->flags = FLOAT_INVALID;
		return special_adjustment(SPECIAL_NAN, sign);
	}
	if (float_is_infinite(a) || float_is_zero(b)) {
		if (!float_is_infinite(a)) {
			work->flags = FLOAT_DIVISION;
		}
		return special_adjustment(SPECIAL_INFINITY, sign);
	}
	if (float_is_zero(a) || float_is_infinite(b)) {
		return special_adjustment(SPECIAL_ZERO, sign);
	}
	(void)to_one(a, &power_a);
	(void)to_one(b, &power_b);
	return scale_adjustment(power_a - power_b);
}

static uint32 root_adjustment(FloatOperation *work, uint32 a)
{
	sint32 power;

	if (float_is_nan(a) || (((a & FLOAT_SIGN) != 0U) && !float_is_zero(a))) {
		if (!float_is_nan(a) || float_is_signaling(a)) {
			work->flags = FLOAT_INVALID;
		}
		return special_adjustment(SPECIAL_NAN, 0U);
	}
	if (float_is_zero(a) || float_is_infinite(a)) {
		return special_adjustment(float_is_zero(a) ? SPECIAL_ZERO : SPECIAL_INFINITY, a & FLOAT_SIGN);
	}
	(void)to_one(a, &power);
	return scale_adjustment(power / 2);
}

/* mkdadj.s fr, fs for fs / fr */
FPU_ARITHMETIC(MKDADJ_S, division_adjustment(&work, FR(1), FR(0)))
FPU_ARITHMETIC(MKSADJ_S, root_adjustment(&work, FR(1)))
FPU_VALUE(ADDEXP_S, WITH_EXPONENT(FR(0), EXPONENT(FR(0)) + EXPONENT(FR(1)) - FLOAT_BIAS) ^ (FR(1) & FLOAT_SIGN))
FPU_VALUE(ADDEXPM_S, WITH_EXPONENT(FR(0), EXPONENT(FR(0)) + ((FR(1) >> 14) & 0xffU) - FLOAT_BIAS)
	^ ((FR(1) << 9) & FLOAT_SIGN))

/* The exponent without the multiple of 8 that is added to it, which goes to added. */
static FloatNumber without_added(uint32 bits, sint32 *added)
{
	sint32 exponent = (sint32)EXPONENT(bits) - 124;
	FloatNumber number;

	*added = (exponent - (exponent & 7)) / 8;
	number.sign = bits & FLOAT_SIGN;
	number.exponent = (exponent & 7) + 124 - FLOAT_BIAS - 23;
	number.value = (bits & FLOAT_FRACTION) | FLOAT_ONE_BIT;
	return number;
}

/* divn.s fr, fs, ft: fr + fs * ft, times 2 to the scale */
static uint32 last_step(FloatOperation *work, uint32 sum, uint32 rest, uint32 factor)
{
	static const uint32 special[] = {
		0U, FLOAT_SIGN, FLOAT_INFINITY, FLOAT_SIGN | FLOAT_INFINITY, FLOAT_NAN, FLOAT_NAN
	};
	sint32 high;
	sint32 low;
	FloatNumber number = without_added(sum, &high);
	FloatNumber product = without_added(factor, &low);
	FloatNumber other = float_number(rest);

	low &= SCALE_LOW_NUM - 1;
	if (float_is_nan(rest)) {
		return rest | FLOAT_QUIET;
	}
	if ((high == SCALE_SPECIAL) && (low < (sint32)(sizeof(special) / sizeof(special[0])))) {
		return special[low];
	}
	if (high >= SCALE_SPECIAL) {
		high -= SCALE_LOW_NUM;
	}
	number.exponent += (SCALE_LOW_NUM * high) + low;
	product.exponent += (SCALE_LOW_NUM * high) + low;
	return float_multiply_add(work, other, product, number);
}

FPU_ARITHMETIC(DIVN_S, last_step(&work, FR(0), FR(1), FR(2)))

/* The other steps round to the nearest number, and their errors are none of the program's. */
FPU_EXECUTE(MADDN_S)
{
	FloatOperation work = {FLOAT_NEAREST, 0U};

	FR(0) = float_accumulate(&work, FR(0), FR(1), FR(2), FALSE);
	return STD_E_OK;
}

FPU_EXECUTE(CONST_S)
{
	static const uint32 constants[16] = {0U, 0x3f800000U, 0x40000000U, 0x3f000000U};

	FR(0) = constants[VALUE(1)];
	return STD_E_OK;
}

/* Minus the number from 1 to below 4 */
static uint32 negative_to_one(uint32 bits)
{
	sint32 power;

	if (float_is_nan(bits)) {
		return bits ^ FLOAT_SIGN;
	}
	return to_one(bits, &power) ^ FLOAT_SIGN;
}

FPU_VALUE(NEXP01_S, negative_to_one(FR(1)))

/*
 * The estimates have 7 bits behind the first: 256 divided by the value in the
 * middle of the numbers with the same first bits, or by its root, less 128.
 * Two are 1 more than that, as in Espressif's emulator: the last reciprocal and
 * the root for 2.8125 (place 90).
 */
/* by the first 7 bits of the fraction */
static const uint8 reciprocals[128] = {
	127, 125, 123, 121, 119, 117, 116, 114, 112, 110, 109, 107, 105, 104, 102, 100,
	 99,  97,  96,  94,  93,  91,  90,  88,  87,  85,  84,  83,  81,  80,  79,  77,
	 76,  75,  74,  72,  71,  70,  69,  68,  66,  65,  64,  63,  62,  61,  60,  59,
	 58,  57,  56,  55,  54,  53,  52,  51,  50,  49,  48,  47,  46,  45,  44,  43,
	 42,  41,  40,  40,  39,  38,  37,  36,  35,  35,  34,  33,  32,  31,  31,  30,
	 29,  28,  28,  27,  26,  25,  25,  24,  23,  23,  22,  21,  21,  20,  19,  19,
	 18,  17,  17,  16,  15,  15,  14,  14,  13,  12,  12,  11,  11,  10,   9,   9,
	  8,   8,   7,   7,   6,   5,   5,   4,   4,   3,   3,   2,   2,   1,   1,   1
};

/* by the first 6 bits of the fraction, for 1 to below 2, then for 2 to below 4 */
static const uint8 root_reciprocals[128] = {
	127, 125, 123, 121, 119, 118, 116, 114, 113, 111, 109, 108, 106, 105, 103, 102,
	100,  99,  97,  96,  95,  93,  92,  91,  90,  88,  87,  86,  85,  84,  83,  82,
	 80,  79,  78,  77,  76,  75,  74,  73,  72,  71,  70,  70,  69,  68,  67,  66,
	 65,  64,  63,  63,  62,  61,  60,  59,  59,  58,  57,  56,  56,  55,  54,  53,
	 52,  51,  50,  48,  47,  46,  44,  43,  42,  41,  40,  39,  38,  37,  35,  34,
	 33,  32,  31,  30,  30,  29,  28,  27,  26,  25,  24,  23,  23,  22,  21,  20,
	 19,  19,  18,  17,  16,  16,  15,  14,  14,  13,  12,  12,  11,  10,  10,   9,
	  9,   8,   7,   7,   6,   6,   5,   4,   4,   3,   3,   2,   2,   1,   1,   0
};

#define ESTIMATE(exponent, bits) (((uint32)(exponent) << 23) | ((uint32)(bits) << 16))

/* 1 / value, from 1 to below 4; the result has its sign */
static uint32 reciprocal(uint32 value)
{
	return (value & FLOAT_SIGN) | ESTIMATE(253U - EXPONENT(value), reciprocals[(value & FLOAT_FRACTION) >> 16]);
}

/* 1 / root of value, the same */
static uint32 root_reciprocal(uint32 value)
{
	uint32 place = (value & FLOAT_FRACTION) >> 17;

	if (EXPONENT(value) != FLOAT_BIAS) {
		place += 64U;
	}
	return (value & FLOAT_SIGN) | ESTIMATE(FLOAT_BIAS - 1, root_reciprocals[place]);
}

static uint32 estimate_division(uint32 bits)
{
	sint32 power;

	return reciprocal(to_one(bits, &power));
}

static uint32 estimate_root(uint32 bits)
{
	sint32 power;

	if (float_is_zero(bits)) {
		return bits | ESTIMATE(FLOAT_BIAS - 1, root_reciprocals[64]);	/* as in Espressif's emulator; no result needs it */
	}
	return root_reciprocal(to_one(bits, &power));
}

FPU_VALUE(DIV0_S, estimate_division(FR(1)))
FPU_VALUE(SQRT0_S, estimate_root(FR(1)))

static uint32 times_power(FloatOperation *work, uint32 estimate, sint32 power)
{
	FloatNumber number = float_number(estimate);

	number.exponent += power;
	return float_round(work, number);
}

/* recip0.s and rsqrt0.s: not only for numbers from 1 to below 4. An estimate has few bits, so nothing is rounded. */
static uint32 estimate_reciprocal(FloatOperation *work, uint32 bits)
{
	uint32 sign = bits & FLOAT_SIGN;
	sint32 power;
	uint32 estimate = reciprocal(to_one(bits, &power));

	if (float_is_nan(bits)) {
		work->flags = float_is_signaling(bits) ? FLOAT_INVALID : 0U;
		return sign | FLOAT_NAN | ((estimate & FLOAT_FRACTION) >> 1);
	}
	if (float_is_zero(bits)) {
		work->flags = FLOAT_DIVISION;
		return sign | FLOAT_INFINITY;
	}
	return float_is_infinite(bits) ? sign : times_power(work, estimate, -power);
}

static uint32 estimate_root_reciprocal(FloatOperation *work, uint32 bits)
{
	uint32 sign = bits & FLOAT_SIGN;
	sint32 power;
	uint32 estimate = root_reciprocal(to_one(bits, &power));

	if (float_is_zero(bits)) {
		work->flags = FLOAT_DIVISION;
		return sign | FLOAT_INFINITY;
	}
	if (float_is_nan(bits) || (sign != 0U)) {
		work->flags = (!float_is_nan(bits) || float_is_signaling(bits)) ? FLOAT_INVALID : 0U;
		return sign | FLOAT_NAN | (estimate & FLOAT_FRACTION);
	}
	return float_is_infinite(bits) ? 0U : times_power(work, estimate, -power / 2);
}

FPU_ARITHMETIC(RECIP0_S, estimate_reciprocal(&work, FR(1)))
FPU_ARITHMETIC(RSQRT0_S, estimate_root_reciprocal(&work, FR(1)))
