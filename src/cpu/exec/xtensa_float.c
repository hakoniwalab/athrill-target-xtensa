#include "xtensa_float.h"

#define TOP_BIT 62	/* where the highest bit goes before an addition: one place is left for the carry */

sint32 float_highest_bit(uint64 value)
{
	sint32 place = 0;
	sint32 step;

	for (step = 32; step > 0; step /= 2) {
		if ((value >> step) != 0U) {
			value >>= step;
			place += step;
		}
	}
	return place;
}

FloatNumber float_number(uint32 bits)
{
	uint32 exponent = (bits >> 23) & 0xffU;
	FloatNumber number;

	number.sign = bits & FLOAT_SIGN;
	number.value = bits & FLOAT_FRACTION;
	if (exponent != 0U) {
		number.value |= FLOAT_ONE_BIT;
		exponent--;
	}
	number.exponent = (sint32)exponent - (FLOAT_BIAS + 22);
	return number;
}

/* The lowest bit of the result is also set when a bit that is lost was. */
static uint64 shift_right(uint64 value, sint32 places)
{
	if (places == 0) {
		return value;
	}
	if (places > 63) {
		return (value != 0U) ? 1U : 0U;
	}
	return (value >> places) | (((value << (64 - places)) != 0U) ? 1U : 0U);
}

static FloatNumber to_top(FloatNumber number)
{
	sint32 places = TOP_BIT - float_highest_bit(number.value);

	number.value = (places >= 0) ? (number.value << places) : shift_right(number.value, -places);
	number.exponent -= places;
	return number;
}

/* Whether a value between two results becomes the larger one. rest: two bits, half and less than half */
static std_bool round_away(FloatRounding rounding, uint32 sign, std_bool odd, uint32 rest)
{
	switch (rounding) {
	case FLOAT_NEAREST:
		return (rest == 3U) || ((rest == 2U) && odd);
	case FLOAT_UP:
		return (rest != 0U) && (sign == 0U);
	case FLOAT_DOWN:
		return (rest != 0U) && (sign != 0U);
	default:
		return FALSE;
	}
}

uint32 float_round(FloatOperation *operation, FloatNumber number)
{
	sint32 exponent;
	uint64 value;
	uint32 rest;
	uint32 result;

	if (number.value == 0U) {
		return number.sign;
	}
	number = to_top(number);
	exponent = number.exponent + TOP_BIT + FLOAT_BIAS;
	/* The 24 bits of the result, and two more */
	value = shift_right(number.value, (TOP_BIT - 25) + ((exponent < 1) ? (1 - exponent) : 0));
	rest = (uint32)value & 3U;
	result = (uint32)(value >> 2);
	if (rest != 0U) {
		operation->flags |= FLOAT_INEXACT | ((exponent < 1) ? FLOAT_UNDERFLOW : 0U);
	}
	if (round_away(operation->rounding, number.sign, (result & 1U) != 0U, rest)) {
		result++;
	}
	if (exponent > 1) {
		if (exponent > 0xfe) {
			exponent = 0xff;
		}
		result += (uint32)(exponent - 1) << 23;
	}
	if (result >= FLOAT_INFINITY) {
		std_bool infinite = round_away(operation->rounding, number.sign, TRUE, 3U);

		operation->flags |= FLOAT_OVERFLOW | FLOAT_INEXACT;
		result = infinite ? FLOAT_INFINITY : (FLOAT_INFINITY - 1U);
	}
	return number.sign | result;
}

/* A sum that is exactly 0, of numbers with different signs */
static uint32 zero_sign(FloatRounding rounding)
{
	return (rounding == FLOAT_DOWN) ? FLOAT_SIGN : 0U;
}

static uint32 add_numbers(FloatOperation *operation, FloatNumber a, FloatNumber b)
{
	if ((a.value == 0U) && (b.value == 0U)) {
		return (a.sign == b.sign) ? a.sign : zero_sign(operation->rounding);
	}
	if (a.value == 0U) {
		return float_round(operation, b);
	}
	if (b.value == 0U) {
		return float_round(operation, a);
	}
	a = to_top(a);
	b = to_top(b);
	if ((a.exponent < b.exponent) || ((a.exponent == b.exponent) && (a.value < b.value))) {
		FloatNumber larger = b;

		b = a;
		a = larger;
	}
	b.value = shift_right(b.value, a.exponent - b.exponent);
	if (a.sign == b.sign) {
		a.value += b.value;
	}
	else if (a.value == b.value) {
		return zero_sign(operation->rounding);
	}
	else {
		a.value -= b.value;
	}
	return float_round(operation, a);
}

uint32 float_multiply_add(FloatOperation *operation, FloatNumber a, FloatNumber b, FloatNumber c)
{
	a.sign ^= b.sign;
	a.exponent += b.exponent;
	a.value *= b.value;
	return add_numbers(operation, a, c);
}

static uint32 quiet(FloatOperation *operation, uint32 nan)
{
	if (float_is_signaling(nan)) {
		operation->flags |= FLOAT_INVALID;
	}
	return nan | FLOAT_QUIET;
}

static uint32 invalid(FloatOperation *operation)
{
	operation->flags |= FLOAT_INVALID;
	return FLOAT_NAN;
}

/* Of two NaNs the second operand is the result. */
static uint32 nan_of(FloatOperation *operation, uint32 a, uint32 b)
{
	uint32 first = float_is_nan(a) ? quiet(operation, a) : 0U;

	return float_is_nan(b) ? quiet(operation, b) : first;
}

uint32 float_add(FloatOperation *operation, uint32 a, uint32 b)
{
	if (float_is_nan(a) || float_is_nan(b)) {
		return nan_of(operation, a, b);
	}
	if (float_is_infinite(a)) {
		return (float_is_infinite(b) && (a != b)) ? invalid(operation) : a;
	}
	return float_is_infinite(b) ? b : add_numbers(operation, float_number(a), float_number(b));
}

uint32 float_subtract(FloatOperation *operation, uint32 a, uint32 b)
{
	return float_add(operation, a, float_is_nan(b) ? b : (b ^ FLOAT_SIGN));
}

uint32 float_multiply(FloatOperation *operation, uint32 a, uint32 b)
{
	uint32 sign = (a ^ b) & FLOAT_SIGN;
	FloatNumber number;
	FloatNumber other;

	if (float_is_nan(a) || float_is_nan(b)) {
		return nan_of(operation, a, b);
	}
	if (float_is_infinite(a) || float_is_infinite(b)) {
		return (float_is_zero(a) || float_is_zero(b)) ? invalid(operation) : (sign | FLOAT_INFINITY);
	}
	number = float_number(a);
	other = float_number(b);
	number.sign = sign;
	number.exponent += other.exponent;
	number.value *= other.value;
	return float_round(operation, number);
}

uint32 float_accumulate(FloatOperation *operation, uint32 c, uint32 a, uint32 b, std_bool subtract)
{
	uint32 sign = (a ^ b ^ (subtract ? FLOAT_SIGN : 0U)) & FLOAT_SIGN;
	FloatNumber number;

	if (float_is_nan(a) || float_is_nan(b) || float_is_nan(c)) {
		uint32 factor = nan_of(operation, a, b);

		return float_is_nan(c) ? quiet(operation, c) : factor;
	}
	if (float_is_infinite(a) || float_is_infinite(b)) {
		if (float_is_zero(a) || float_is_zero(b) || (float_is_infinite(c) && ((c & FLOAT_SIGN) != sign))) {
			return invalid(operation);
		}
		return sign | FLOAT_INFINITY;
	}
	if (float_is_infinite(c)) {
		return c;
	}
	number = float_number(a);
	number.sign ^= subtract ? FLOAT_SIGN : 0U;
	return float_multiply_add(operation, number, float_number(b), float_number(c));
}

sint64 float_to_integer(FloatOperation *operation, FloatNumber number)
{
	uint64 value = number.value;
	uint32 rest;

	if (value == 0U) {
		return 0;
	}
	if ((float_highest_bit(value) + number.exponent) > 40) {
		value = 1ULL << 40;	/* much more than any result has room for */
	}
	else if (number.exponent >= 0) {
		value <<= number.exponent;
	}
	else {
		value = shift_right(value << 2, -number.exponent);
		rest = (uint32)value & 3U;
		value >>= 2;
		if (rest != 0U) {
			operation->flags |= FLOAT_INEXACT;
		}
		if (round_away(operation->rounding, number.sign, (value & 1U) != 0U, rest)) {
			value++;
		}
	}
	return (number.sign != 0U) ? -(sint64)value : (sint64)value;
}

FloatOrder float_compare(uint32 a, uint32 b)
{
	if (float_is_nan(a) || float_is_nan(b)) {
		return FLOAT_UNORDERED;
	}
	if ((a == b) || (float_is_zero(a) && float_is_zero(b))) {
		return FLOAT_EQUAL;
	}
	if (((a ^ b) & FLOAT_SIGN) != 0U) {
		return ((a & FLOAT_SIGN) != 0U) ? FLOAT_LESS : FLOAT_GREATER;
	}
	return ((a < b) != ((a & FLOAT_SIGN) != 0U)) ? FLOAT_LESS : FLOAT_GREATER;
}
