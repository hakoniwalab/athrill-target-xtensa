/*
 * Calls so deep that the 64 registers are not enough, with call4, call8 and
 * call12 mixed, and some ordinary C.
 */
#include <stdarg.h>
#include <stdint.h>

#define RESULTS 24
#define WORDS 5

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

int main(void)
{
	static int32_t values[500];
	uint32_t i;
	uint32_t row;

	for (row = 0U; row < RESULTS; row++) {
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
	return 0;
}
