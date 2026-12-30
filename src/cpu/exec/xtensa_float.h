/*
 * Single precision with integers only: neither the host's rounding mode nor
 * what its compiler does with floating point can change a result.
 */
#ifndef XTENSA_FLOAT_H
#define XTENSA_FLOAT_H

#include "std_types.h"

#define FLOAT_SIGN 0x80000000U
#define FLOAT_INFINITY 0x7f800000U
#define FLOAT_NAN 0x7fc00000U
#define FLOAT_QUIET 0x00400000U
#define FLOAT_FRACTION 0x007fffffU
#define FLOAT_ONE_BIT 0x00800000U	/* what a normal number has before its fraction */
#define FLOAT_BIAS 127

/* FCR, bits 0 and 1 */
typedef enum {
	FLOAT_NEAREST = 0, FLOAT_TO_ZERO, FLOAT_UP, FLOAT_DOWN
} FloatRounding;

/* The flags in FSR: Tensilica's sys/fenv.h in newlib has the bits */
#define FLOAT_INEXACT 0x080U
#define FLOAT_UNDERFLOW 0x100U
#define FLOAT_OVERFLOW 0x200U
#define FLOAT_DIVISION 0x400U
#define FLOAT_INVALID 0x800U

/* A finite number: value times 2 to the exponent, without rounding */
typedef struct {
	uint32 sign;	/* FLOAT_SIGN or 0 */
	sint32 exponent;
	uint64 value;
} FloatNumber;

typedef struct {
	FloatRounding rounding;
	uint32 flags;	/* raised by the operation */
} FloatOperation;

static inline std_bool float_is_nan(uint32 bits)
{
	return (bits & ~FLOAT_SIGN) > FLOAT_INFINITY;
}

static inline std_bool float_is_signaling(uint32 bits)
{
	return float_is_nan(bits) && ((bits & FLOAT_QUIET) == 0U);
}

static inline std_bool float_is_infinite(uint32 bits)
{
	return (bits & ~FLOAT_SIGN) == FLOAT_INFINITY;
}

static inline std_bool float_is_zero(uint32 bits)
{
	return (bits & ~FLOAT_SIGN) == 0U;
}

/* bits is finite */
FloatNumber float_number(uint32 bits);
/* The place of the highest bit; value is not 0. */
sint32 float_highest_bit(uint64 value);

/* The nearest number, or the next one in the direction of the rounding */
uint32 float_round(FloatOperation *operation, FloatNumber number);
/* a * b + c with one rounding; all finite */
uint32 float_multiply_add(FloatOperation *operation, FloatNumber a, FloatNumber b, FloatNumber c);

uint32 float_add(FloatOperation *operation, uint32 a, uint32 b);
uint32 float_subtract(FloatOperation *operation, uint32 a, uint32 b);
uint32 float_multiply(FloatOperation *operation, uint32 a, uint32 b);
/* c + a * b, or c - a * b */
uint32 float_accumulate(FloatOperation *operation, uint32 c, uint32 a, uint32 b, std_bool subtract);
/* number to an integer with a sign in 64 bits; more than that becomes the largest */
sint64 float_to_integer(FloatOperation *operation, FloatNumber number);

typedef enum {
	FLOAT_LESS, FLOAT_EQUAL, FLOAT_GREATER, FLOAT_UNORDERED
} FloatOrder;

FloatOrder float_compare(uint32 a, uint32 b);

#endif
