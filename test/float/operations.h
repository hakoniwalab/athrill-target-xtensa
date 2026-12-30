/*
 * Each instruction of the FPU as a function of up to three words, and the
 * division and square roots of GCC's library, which are made of them.
 */
#ifndef OPERATIONS_H
#define OPERATIONS_H

#include <stdint.h>

static inline float as_float(uint32_t bits)
{
	union {
		uint32_t bits;
		float value;
	} both = {bits};

	return both.value;
}

static inline uint32_t as_bits(float value)
{
	union {
		float value;
		uint32_t bits;
	} both = {value};

	return both.bits;
}

/* c is in the result register before */
#define FLOAT_RESULT(name, text) \
static __attribute__((noinline)) uint32_t run_##name(uint32_t a, uint32_t b, uint32_t c) \
{ \
	float result = as_float(c); \
\
	__asm__ volatile(text : [r] "+f"(result) : [a] "f"(as_float(a)), [b] "f"(as_float(b)), [i] "r"(a), [n] "r"(b)); \
	return as_bits(result); \
}

#define INTEGER_RESULT(name, text) \
static __attribute__((noinline)) uint32_t run_##name(uint32_t a, uint32_t b, uint32_t c) \
{ \
	uint32_t result = c; \
\
	(void)b; \
	__asm__ volatile(text : [r] "+a"(result) : [a] "f"(as_float(a))); \
	return result; \
}

#define COMPARISON(name, text) \
static __attribute__((noinline)) uint32_t run_##name(uint32_t a, uint32_t b, uint32_t c) \
{ \
	uint32_t result; \
\
	(void)c; \
	__asm__ volatile(text " b5, %[a], %[b]\n\tmovi %[r], 0\n\tmovi a15, 1\n\tmovt %[r], a15, b5" \
		: [r] "=&a"(result) : [a] "f"(as_float(a)), [b] "f"(as_float(b)) : "a15", "b0"); \
	return result; \
}

FLOAT_RESULT(add, "add.s %[r], %[a], %[b]")
FLOAT_RESULT(sub, "sub.s %[r], %[a], %[b]")
FLOAT_RESULT(mul, "mul.s %[r], %[a], %[b]")
FLOAT_RESULT(madd, "madd.s %[r], %[a], %[b]")
FLOAT_RESULT(msub, "msub.s %[r], %[a], %[b]")
FLOAT_RESULT(maddn, "maddn.s %[r], %[a], %[b]")
FLOAT_RESULT(any_divn, "divn.s %[r], %[a], %[b]")
FLOAT_RESULT(abs, "abs.s %[r], %[a]")
FLOAT_RESULT(neg, "neg.s %[r], %[a]")
FLOAT_RESULT(mov, "mov.s %[r], %[a]")
FLOAT_RESULT(addexp, "addexp.s %[r], %[a]")
FLOAT_RESULT(addexpm, "addexpm.s %[r], %[a]")
FLOAT_RESULT(mkdadj, "mkdadj.s %[r], %[a]")
FLOAT_RESULT(mksadj, "mksadj.s %[r], %[a]")
FLOAT_RESULT(nexp01, "nexp01.s %[r], %[a]")
FLOAT_RESULT(div0, "div0.s %[r], %[a]")
FLOAT_RESULT(sqrt0, "sqrt0.s %[r], %[a]")
FLOAT_RESULT(recip0, "recip0.s %[r], %[a]")
FLOAT_RESULT(rsqrt0, "rsqrt0.s %[r], %[a]")
FLOAT_RESULT(moveqz, "moveqz.s %[r], %[a], %[n]")
FLOAT_RESULT(movnez, "movnez.s %[r], %[a], %[n]")
FLOAT_RESULT(movltz, "movltz.s %[r], %[a], %[n]")
FLOAT_RESULT(movgez, "movgez.s %[r], %[a], %[n]")
FLOAT_RESULT(movf, "ueq.s b3, %[a], %[b]\n\tmovf.s %[r], %[a], b3")
FLOAT_RESULT(movt, "ueq.s b3, %[a], %[b]\n\tmovt.s %[r], %[a], b3")
FLOAT_RESULT(float0, "float.s %[r], %[i], 0")
FLOAT_RESULT(float1, "float.s %[r], %[i], 1")
FLOAT_RESULT(float15, "float.s %[r], %[i], 15")
FLOAT_RESULT(ufloat0, "ufloat.s %[r], %[i], 0")
FLOAT_RESULT(ufloat15, "ufloat.s %[r], %[i], 15")
/*
 * What the library's sequences can have: what is left of a dividend is below 2;
 * the exponent of the sum has a scale up to 2 to the power of 255, or it is 223
 * and that of the factor says which zero, infinity or NaN the result is. For
 * the rest see docs/undecided.md.
 */
static uint32_t run_divn(uint32_t a, uint32_t b, uint32_t c)
{
	if ((c & 0x60000000U) == 0x60000000U) {
		c = (c & 0x807fffffU) | (223U << 23);
		b = (b & 0x807fffffU) | ((127U + (8U * ((b >> 23) % 6U))) << 23);
	}
	return run_any_divn(a & 0xbfffffffU, b, c);
}

INTEGER_RESULT(round0, "round.s %[r], %[a], 0")
INTEGER_RESULT(round15, "round.s %[r], %[a], 15")
INTEGER_RESULT(trunc0, "trunc.s %[r], %[a], 0")
INTEGER_RESULT(trunc1, "trunc.s %[r], %[a], 1")
INTEGER_RESULT(floor0, "floor.s %[r], %[a], 0")
INTEGER_RESULT(floor15, "floor.s %[r], %[a], 15")
INTEGER_RESULT(ceil0, "ceil.s %[r], %[a], 0")
INTEGER_RESULT(ceil15, "ceil.s %[r], %[a], 15")
INTEGER_RESULT(utrunc0, "utrunc.s %[r], %[a], 0")
INTEGER_RESULT(utrunc15, "utrunc.s %[r], %[a], 15")
COMPARISON(un, "un.s")
COMPARISON(oeq, "oeq.s")
COMPARISON(ueq, "ueq.s")
COMPARISON(olt, "olt.s")
COMPARISON(ult, "ult.s")
COMPARISON(ole, "ole.s")
COMPARISON(ule, "ule.s")

float __divsf3(float a, float b);
float __ieee754_sqrtf(float a);
float __recipsf2(float a);
float __rsqrtsf2(float a);

#define LIBRARY(name, call) \
static __attribute__((noinline)) uint32_t run_##name(uint32_t a, uint32_t b, uint32_t c) \
{ \
	(void)b; \
	(void)c; \
	return as_bits(call); \
}

LIBRARY(div, __divsf3(as_float(a), as_float(b)))
LIBRARY(sqrt, __ieee754_sqrtf(as_float(a)))
LIBRARY(recip, __recipsf2(as_float(a)))
LIBRARY(rsqrt, __rsqrtsf2(as_float(a)))

typedef uint32_t (*Operation)(uint32_t a, uint32_t b, uint32_t c);

#endif
