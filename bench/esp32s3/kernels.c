/* Copyright 2026 Hakoniwa Laboratory
 * SPDX-License-Identifier: MIT
 *
 * Calculations to time an emulator of the ESP32-S3 with: the same as bench/esp32c3 of athrill-target-riscv has.
 * The mask ROM loads the program from flash into SRAM. PROGRAM selects one, ROUNDS says how often it runs.
 * It prints the clocks it took and its result.
 */
typedef unsigned int u32;
typedef unsigned short u16;
typedef short s16;
typedef unsigned char u8;

#define REG(address) (*(volatile u32 *)(address))
#define NOINLINE __attribute__((noinline))

static void put(char c)
{
	while (((REG(0x6000001cU) >> 16) & 0x3ffU) >= 120U) {	/* the transmitter's FIFO */
	}
	REG(0x60000000U) = (u32)c;
}

static void write_text(const char *s)
{
	while (*s) {
		put(*s++);
	}
}

static void write_hex(u32 value)
{
	for (int shift = 28; shift >= 0; shift -= 4) {
		put("0123456789abcdef"[(value >> shift) & 15U]);
	}
}

#if PROGRAM == 0
/* tables: fill, Shell sort, CRC-32 bit by bit, a linked list, products, a remainder */
static u32 a[256], b[256];
static u8 t[256];
static struct node { struct node *next; u32 value; } nodes[128];

NOINLINE static u32 calculate(u32 rounds)
{
	u32 s = 1;

	for (u32 i = 0; i < 128; i++) {
		nodes[i].next = &nodes[(i * 37U + 1U) & 127U];
		nodes[i].value = i;
	}
	while (rounds--) {
		for (u32 i = 0; i < 256; i++) {
			s = s * 1664525U + 1013904223U;
			a[i] = s >> 8;
			t[i] = (u8)(s >> 24);
		}
		for (u32 gap = 128; gap; gap >>= 1) {
			for (u32 i = gap; i < 256; i++) {
				u32 value = a[i], j = i;
				for (; j >= gap && a[j - gap] > value; j -= gap) {
					a[j] = a[j - gap];
				}
				a[j] = value;
			}
		}
		for (u32 i = 0; i < 256; i++) {
			s ^= t[i];
			for (int k = 0; k < 8; k++) {
				s = (s >> 1) ^ (0xedb88320U & (0U - (s & 1U)));
			}
		}
		struct node *p = nodes;
		for (u32 i = 0; i < 512; i++) {
			s += p->value;
			p = p->next;
		}
		for (u32 i = 0; i < 256; i++) {
			b[i] = a[i] * a[255 - i] + b[(i + 1) & 255];
		}
		s += b[s & 255] + a[s & 255] % 1000U;
	}
	return s;
}

#elif PROGRAM == 1
/* chain: 128 instructions in a row, each needs the result of the one before */
NOINLINE static u32 calculate(u32 rounds)
{
	u32 x = 1, y = 2, z = 3;

	while (rounds--) {
		__asm__ volatile (".rept 32\nadd %0,%0,%1\nxor %1,%1,%2\nslli %2,%0,3\nsub %0,%0,%2\n.endr"
			: "+r"(x), "+r"(y), "+r"(z));
	}
	return x + y + z;
}

#else
/* calls: a list sorted through a function pointer, small matrices, a state machine on text, and a CRC-16 of it all */
static struct item { struct item *next; s16 key, at; } items[64];
static s16 left[10][10], right[10][10];
static int product[10][10];
enum { START, SIGN, WHOLE, FRACTION, EXPONENT, BAD, STATES };

NOINLINE static u16 crc16(u16 crc, u32 value, int bits)
{
	while (bits--) {
		u32 differs = (crc ^ value) & 1U;
		value >>= 1;
		crc >>= 1;
		if (differs) {
			crc ^= 0xa001U;
		}
	}
	return crc;
}

NOINLINE static int by_key(const struct item *x, const struct item *y) { return x->key - y->key; }
NOINLINE static int by_place(const struct item *x, const struct item *y) { return x->at - y->at; }

/* merge sort from the bottom up */
NOINLINE static struct item *sort(struct item *list, int (*order)(const struct item *, const struct item *))
{
	for (int run = 1;; run *= 2) {
		struct item *p = list, *tail = 0;
		int merges = 0;

		list = 0;
		while (p) {
			struct item *q = p;
			int np = 0, nq = run;

			merges++;
			while (np < run && q) {
				np++;
				q = q->next;
			}
			while (np > 0 || (nq > 0 && q)) {
				struct item *next;
				if (np == 0 || (nq > 0 && q && order(p, q) > 0)) {
					next = q;
					q = q->next;
					nq--;
				} else {
					next = p;
					p = p->next;
					np--;
				}
				if (tail) {
					tail->next = next;
				} else {
					list = next;
				}
				tail = next;
			}
			p = q;
		}
		tail->next = 0;
		if (merges <= 1) {
			return list;
		}
	}
}

NOINLINE static u32 multiply(int add)
{
	u32 sum = 0;

	for (int i = 0; i < 10; i++) {
		for (int j = 0; j < 10; j++) {
			left[i][j] = (s16)(left[i][j] + add);
		}
	}
	for (int i = 0; i < 10; i++) {
		for (int j = 0; j < 10; j++) {
			int value = 0;
			for (int k = 0; k < 10; k++) {
				value += left[i][k] * right[k][j];
			}
			product[i][j] = value;
			sum += (u32)((value >> 2) & 15) * (u32)((value >> 5) & 127);
		}
	}
	return sum;
}

/* What kind of number the text up to the next comma is */
NOINLINE static int number(const char **text, u32 *count)
{
	int state = START;

	for (; **text && **text != ','; (*text)++) {
		char c = **text;
		int digit = c >= '0' && c <= '9';

		count[state]++;
		switch (state) {
		case START: state = digit ? WHOLE : (c == '+' || c == '-') ? SIGN : c == '.' ? FRACTION : BAD; break;
		case SIGN: state = digit ? WHOLE : c == '.' ? FRACTION : BAD; break;
		case WHOLE: state = digit ? WHOLE : c == '.' ? FRACTION : c == 'e' ? EXPONENT : BAD; break;
		case FRACTION: state = digit ? FRACTION : c == 'e' ? EXPONENT : BAD; break;
		case EXPONENT: state = digit || c == '-' ? EXPONENT : BAD; break;
		default: break;
		}
	}
	if (**text) {
		(*text)++;
	}
	return state;
}

NOINLINE static u32 calculate(u32 rounds)
{
	static const char numbers[] = "2026,-31,+7,3.25,.5,-12.75,6.02e23,-1.6e-19,9e9,12a,x1,4.4.4,-,1e5e";
	struct item *list = items;
	u16 crc = 0xffff;

	for (int i = 0; i < 64; i++) {
		items[i].next = i < 63 ? &items[i + 1] : 0;
		items[i].key = (s16)((i * 29) & 63);
		items[i].at = (s16)i;
	}
	for (int i = 0; i < 10; i++) {
		for (int j = 0; j < 10; j++) {
			left[i][j] = (s16)(i * 7 + j);
			right[i][j] = (s16)(j * 5 - i);
		}
	}
	while (rounds--) {
		u32 count[STATES] = {0}, found = 0;
		const char *text = numbers;

		list = sort(list, by_key);
		for (s16 key = 0; key < 64; key += 7) {
			const struct item *e = list;
			while (e && e->key != key) {
				e = e->next;
			}
			found += e ? (u32)e->at : 0U;
		}
		list = sort(list, by_place);
		for (const struct item *e = list; e; e = e->next) {
			crc = crc16(crc, (u32)e->key, 16);
		}
		crc = crc16(crc, multiply((int)(rounds & 3U) - 1), 32);
		crc = crc16(crc, found, 16);
		while (*text) {
			count[number(&text, count)]++;
		}
		for (int i = 0; i < STATES; i++) {
			crc = crc16(crc, count[i], 16);
		}
	}
	return crc;
}
#endif

static u32 clocks(void)
{
	u32 value;

	__asm__ volatile ("rsr.ccount %0" : "=r"(value));
	return value;
}

void main(void)
{
	extern u32 bss_start[], bss_end[];
	u32 before, after, result;

	/* The watchdogs off, and 240 MHz from the PLL of 480 MHz */
	REG(0x600080b0U) = 0x50d83aa1U;
	REG(0x60008098U) = 0U;
	REG(0x6001f064U) = 0x50d83aa1U;
	REG(0x6001f048U) = 0U;
	REG(0x600c0010U) = (REG(0x600c0010U) & ~7U) | 6U;
	REG(0x600c0060U) = (REG(0x600c0060U) & ~0xfffU) | (1U << 10);
	for (u32 *p = bss_start; p != bss_end; p++) {
		*p = 0;
	}
	before = clocks();
	result = calculate(ROUNDS);
	after = clocks();
	write_text("\nS3 clocks ");
	write_hex(after - before);
	write_text(" result ");
	write_hex(result);
	write_text("\nDONE\n");
}
