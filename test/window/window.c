/*
 * Calls so deep that the 64 registers are not enough, with call4, call8 and
 * call12 mixed, and some ordinary C.
 */
#include <stdarg.h>
#include <stdint.h>

#define ROWS 24
#ifdef INTERRUPTS
#define RESULTS (ROWS + 1)	/* the last one: about the interrupts */
#else
#define RESULTS ROWS
#endif
#define WORDS 7

const uint32_t words = WORDS;
const uint32_t blocks = RESULTS;
uint32_t results[RESULTS][64];

typedef uint32_t (*Function)(uint32_t);
uint32_t call_with_4(Function function, uint32_t value);
uint32_t call_with_12(Function function, uint32_t value);

static uint32_t seed;
static uint32_t checksum(const void *data, uint32_t size);

static uint32_t next(void)
{
	seed = (seed * 1664525U) + 1013904223U;
	return seed >> 7;
}

/* Many values that live across the call */
static __attribute__((noinline)) uint32_t deep(uint32_t depth)
{
	uint32_t a = next();
	uint32_t b = next() ^ depth;
	uint32_t c = a * b;
	uint32_t below = 1U;

	if (depth > 0U) {
		uint32_t kind = next() % 3U;

		if (kind == 0U) {
			below = call_with_4(deep, depth - 1U);
		}
		else if (kind == 1U) {
			below = deep(depth - 1U);
		}
		else {
			below = call_with_12(deep, depth - 1U);
		}
	}
	return (below * 31U) + (a ^ (b << 3)) + (c / ((b & 0xffU) + 1U));
}

static __attribute__((noinline)) uint32_t fibonacci(uint32_t n)
{
	return (n < 2U) ? n : (fibonacci(n - 1U) + fibonacci(n - 2U));
}

static __attribute__((noinline)) uint32_t ackermann(uint32_t m, uint32_t n)
{
	if (m == 0U) {
		return n + 1U;
	}
	return ackermann(m - 1U, (n == 0U) ? 1U : ackermann(m, n - 1U));
}

static void sort(int32_t *values, int32_t low, int32_t high)
{
	int32_t middle = values[(low + high) / 2];
	int32_t i = low;
	int32_t j = high;

	while (i <= j) {
		while (values[i] < middle) {
			i++;
		}
		while (values[j] > middle) {
			j--;
		}
		if (i <= j) {
			int32_t value = values[i];

			values[i++] = values[j];
			values[j--] = value;
		}
	}
	if (low < j) {
		sort(values, low, j);
	}
	if (i < high) {
		sort(values, i, high);
	}
}

static __attribute__((noinline)) uint32_t sum(uint32_t count, ...)
{
	va_list arguments;
	uint64_t total = 0U;

	va_start(arguments, count);
	while (count-- > 0U) {
		total = (total * 7U) + va_arg(arguments, uint32_t);
	}
	va_end(arguments);
	return (uint32_t)(total % 1000003U);
}

/* A frame whose size is not known: the stack pointer moves inside the function. */
static __attribute__((noinline)) uint32_t variable_frame(uint32_t size)
{
	uint8_t bytes[size];
	uint32_t i;

	for (i = 0U; i < size; i++) {
		bytes[i] = (uint8_t)next();
	}
	return checksum(bytes, size);
}

static uint32_t checksum(const void *data, uint32_t size)
{
	const uint8_t *bytes = data;
	uint32_t crc = 0xffffffffU;
	uint32_t i;
	uint32_t bit;

	for (i = 0U; i < size; i++) {
		crc ^= bytes[i];
		for (bit = 0U; bit < 8U; bit++) {
			crc = (crc >> 1) ^ (0xedb88320U & (0U - (crc & 1U)));
		}
	}
	return ~crc;
}

#ifdef INTERRUPTS
#define WRITE_SPECIAL(name, value) __asm__ volatile("wsr." #name " %0\n\trsync" : : "r"((uint32_t)(value)))
#define SOFTWARE_LEVEL3 (1U << 29)
#ifndef LEVEL1_CLOCKS
#define LEVEL1_CLOCKS 1511U
#endif

extern volatile uint32_t alloca_count;	/* movsp with an exception */
extern volatile uint32_t level5_count;
extern volatile uint32_t level5_in_exception;
static volatile uint32_t level1_count;
static volatile uint32_t level3_count;
static volatile uint32_t level3_inside;	/* came while level 1 ran */
static volatile uint32_t inside_level1;
static uint32_t interrupt_sum;

static uint32_t ccount(void)
{
	uint32_t value;

	__asm__ volatile("rsr.ccount %0" : "=r"(value));
	return value;
}

/* The program's own numbers go on as if nothing had been. */
static uint32_t work(uint32_t number)
{
	uint32_t program = seed;
	uint32_t result;

	seed = number;
	result = deep(number % 11U);
	seed = program;
	return result;
}

void level1(void)
{
	inside_level1 = 1U;
	level1_count++;
	if ((level1_count % 3U) == 0U) {
		WRITE_SPECIAL(intset, SOFTWARE_LEVEL3);
	}
	interrupt_sum = (interrupt_sum * 31U) + work(level1_count);
	WRITE_SPECIAL(ccompare0, ccount() + LEVEL1_CLOCKS);
	inside_level1 = 0U;
}

void level3(void)
{
	WRITE_SPECIAL(intclear, SOFTWARE_LEVEL3);
	level3_count++;
	level3_inside += inside_level1;
	interrupt_sum += work(level3_count + 7U);
}
#endif

int main(void)
{
	static int32_t values[500];
	uint32_t i;
	uint32_t row;

#ifdef INTERRUPTS
	WRITE_SPECIAL(ccompare0, ccount() + 1000U);
	WRITE_SPECIAL(ccompare2, ccount() + 1000U);
	WRITE_SPECIAL(intenable, (1U << 6) | (1U << 16) | SOFTWARE_LEVEL3);
	WRITE_SPECIAL(ps, 0x40020U);
#endif
	for (row = 0U; row < ROWS; row++) {
		seed = row;
		for (i = 0U; i < 500U; i++) {
			values[i] = (int32_t)(next() - (next() << 9));
		}
		sort(values, 0, 499);
		for (i = 1U; i < 500U; i++) {
			if (values[i - 1U] > values[i]) {
				return 1;
			}
		}
		results[row][0] = deep(row * 4U);
		results[row][1] = checksum(values, sizeof(values));
		results[row][2] = (row < 16U) ? fibonacci(row) : ackermann(2U, row);
		results[row][3] = sum(9U, row, 2U, seed, 4U, row * row, 6U, next(), 8U, 9U);
		results[row][4] = variable_frame((row * 37U) + 1U);
	}
#ifdef INTERRUPTS
	WRITE_SPECIAL(intenable, 0U);
	results[ROWS][0] = level1_count;
	results[ROWS][1] = level3_count;
	results[ROWS][2] = level3_inside;
	results[ROWS][3] = level5_count;
	results[ROWS][4] = level5_in_exception;
	results[ROWS][5] = interrupt_sum;
	results[ROWS][6] = alloca_count;
#endif
	return 0;
}
