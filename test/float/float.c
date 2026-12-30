/*
 * Every instruction of the FPU and the library's division and roots, on all
 * pairs of the special values below and on random words. A line has the number
 * of the operation, the kind of values, a checksum of the results, and the last
 * three of them. esp-emu rounds to nearest only and raises no flags: rounding.c
 * has those.
 */
#include "operations.h"

#ifndef SEED
#define SEED 1U
#endif
#ifndef RANDOM_NUM
#define RANDOM_NUM 400U
#endif

static const uint32_t values[] = {
	0x00000000U, 0x80000000U, 0x00000001U, 0x80000001U, 0x007fffffU, 0x00800000U, 0x00800001U, 0x80ffffffU,
	0x34000000U, 0x3effffffU, 0x3f000000U, 0x3f7fffffU, 0x3f800000U, 0xbf800001U, 0x3fc00000U, 0x40000000U,
	0x40400000U, 0xc0200000U, 0x40800000U, 0x4b7fffffU, 0x4effffffU, 0x4f000000U, 0xcf000000U, 0x7f000000U,
	0x7f7fffffU, 0xff7fffffU, 0x7f800000U, 0xff800000U, 0x7fc00123U, 0xffc00456U, 0x7f800789U, 0xff800abcU
};
#define VALUE_NUM (sizeof(values) / sizeof(values[0]))

static const Operation operations[] = {
	run_add, run_sub, run_mul, run_madd, run_msub, run_maddn, run_divn, run_abs,
	run_neg, run_mov, run_addexp, run_addexpm, run_mkdadj, run_mksadj, run_nexp01, run_div0,
	run_sqrt0, run_recip0, run_rsqrt0, run_moveqz, run_movnez, run_movltz, run_movgez, run_movf,
	run_movt, run_float0, run_float1, run_float15, run_ufloat0, run_ufloat15, run_round0, run_round15,
	run_trunc0, run_trunc1, run_floor0, run_floor15, run_ceil0, run_ceil15, run_utrunc0, run_utrunc15,
	run_un, run_oeq, run_ueq, run_olt, run_ult, run_ole, run_ule, run_div,
	run_sqrt, run_recip, run_rsqrt
};
#define OPERATION_NUM (sizeof(operations) / sizeof(operations[0]))

/* Special values; any words; words with an exponent near that of 1 */
#define KIND_NUM 3U
#define WORDS 6

extern const uint32_t words;
extern const uint32_t blocks;
const uint32_t words = WORDS;
const uint32_t blocks = OPERATION_NUM * KIND_NUM;
uint32_t results[OPERATION_NUM * KIND_NUM][64];

static uint32_t seed;

static uint32_t next(void)
{
	seed ^= seed << 13;
	seed ^= seed >> 17;
	seed ^= seed << 5;
	return seed;
}

static uint32_t near_one(void)
{
	uint32_t word = next();

	return (word & 0x807fffffU) | ((112U + ((word >> 23) & 0x1fU)) << 23);
}

static void add_result(uint32_t *line, uint32_t result)
{
	line[2] = ((line[2] << 5) | (line[2] >> 27)) ^ result;
	line[2] *= 0x01000193U;
	line[3] = line[4];
	line[4] = line[5];
	line[5] = result;
}

int main(void)
{
	uint32_t enable = 1U;

	seed = SEED;
	__asm__ volatile("wsr.cpenable %0\n\trsync" : : "a"(enable));
	for (uint32_t i = 0U; i < OPERATION_NUM; i++) {
		Operation operation = operations[i];

		for (uint32_t kind = 0U; kind < KIND_NUM; kind++) {
			uint32_t *line = results[(i * KIND_NUM) + kind];

			line[0] = i;
			line[1] = kind;
			if (kind == 0U) {
				for (uint32_t pair = 0U; pair < (VALUE_NUM * VALUE_NUM); pair++) {
					uint32_t third = values[((pair * 21U) + 1U) % VALUE_NUM];

					add_result(line, operation(values[pair / VALUE_NUM], values[pair % VALUE_NUM], third));
				}
				continue;
			}
			for (uint32_t count = 0U; count < RANDOM_NUM; count++) {
				uint32_t a = (kind == 1U) ? next() : near_one();
				uint32_t b = (kind == 1U) ? next() : near_one();
				uint32_t c = (kind == 1U) ? next() : near_one();

				add_result(line, operation(a, b, c));
			}
		}
	}
	return 0;
}
