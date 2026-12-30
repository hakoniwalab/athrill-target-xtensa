/*
 * The four roundings and the flags: rounding.py makes the values, and the
 * right results with fractions.
 */
#include "operations.h"

typedef struct {
	uint32_t operation;
	uint32_t a;
	uint32_t b;
	uint32_t c;
} Case;

#define OPERATION(name) run_##name
#include "rounding_cases.h"

#define CASE_NUM (sizeof(cases) / sizeof(cases[0]))
#define ROUNDING_NUM 4U
#define WORDS (4U + (2U * ROUNDING_NUM))

extern const uint32_t words;
extern const uint32_t blocks;
const uint32_t words = WORDS;
const uint32_t blocks = CASE_NUM;
uint32_t results[CASE_NUM][64];

int main(void)
{
	uint32_t enable = 1U;

	__asm__ volatile("wsr.cpenable %0\n\trsync" : : "a"(enable));
	for (uint32_t i = 0U; i < CASE_NUM; i++) {
		const Case *one = &cases[i];
		uint32_t *line = results[i];

		line[0] = one->operation;
		line[1] = one->a;
		line[2] = one->b;
		line[3] = one->c;
		for (uint32_t rounding = 0U; rounding < ROUNDING_NUM; rounding++) {
			uint32_t none = 0U;

			__asm__ volatile("wur.fcr %0\n\twur.fsr %1" : : "a"(rounding), "a"(none));
			line[4U + (2U * rounding)] = operations[one->operation](one->a, one->b, one->c);
			__asm__ volatile("rur.fsr %0" : "=a"(line[5U + (2U * rounding)]));
		}
	}
	return 0;
}
