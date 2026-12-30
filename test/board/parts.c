/*
 * GPIO, PWM and I2C of the ESP32-S3, each with its interrupts: a pin that
 * follows its register, a pin with the LEDC on it, and a memory 24LC64 on I2C0;
 * then both A/D converters at the voltage of their calibration (parts.dts). What is printed does not depend on how fast the program runs.
 *
 * With GPIO_ONLY it ends after the first pin: in esp-emu no PWM reaches a pin,
 * and it has no such memory.
 */
#include "board.h"

#define GPIO(offset) REGISTER(0x60004000U + (offset))
#define GPIO_STATUS_CLEAR_ADDRESS 0x6000404cU
#define IO_MUX(pin) REGISTER(0x60009004U + (4U * (pin)))
#define PIN(pin) GPIO(0x74U + (4U * (pin)))
#define SIGNAL_TO_PIN(pin) GPIO(0x554U + (4U * (pin)))
#define PIN_TO_SIGNAL(signal) GPIO(0x154U + (4U * (signal)))
#define LEDC(offset) REGISTER(0x60019000U + (offset))
#define I2C(offset) REGISTER(0x60013000U + (offset))
#define I2C_CLEAR_ADDRESS 0x60013024U
#define SYSTIMER(offset) REGISTER(0x60023000U + (offset))
#define PERIPHERAL_CLOCKS REGISTER(0x600c0018U)
#define PERIPHERAL_RESETS REGISTER(0x600c0020U)
#define I2C0_BIT (1U << 7)
#define LEDC_BIT (1U << 11)

#define SENS(offset) REGISTER(0x60008800U + (offset))
#define EFUSE_BLOCK1(word) REGISTER(0x60007044U + (4U * (word)))
#define EFUSE_BLOCK2(word) REGISTER(0x6000705cU + (4U * (word)))

#define SOURCE_GPIO 16U
#define SOURCE_I2C0 42U
#define GPIO_INTERRUPT 19U	/* level 2 */
#define I2C_INTERRUPT 20U	/* level 2 */

/* The matrix of the GPIOs */
#define SIGNAL_LEDC0 73U
#define SIGNAL_I2C0_SCL 89U
#define SIGNAL_I2C0_SDA 90U
#define SIGNAL_GPIO 256U

/* IO_MUX: the matrix is on the pin, which can be read; and with a pull-up */
#define MATRIX_AND_INPUT ((1U << 12) | (2U << 10) | (1U << 9))
#define PULL_UP (1U << 8)

/* PINn: interrupts of the CPU for one or both edges */
#define OPEN_DRAIN (1U << 2)
#define RISING ((1U << 13) | (1U << 7))
#define BOTH_EDGES ((1U << 13) | (3U << 7))

#define SWITCHED_PIN 4U
#define PWM_PIN 5U
#define SDA_PIN 8U
#define SCL_PIN 9U
#define SWITCHES 20U
#define PERIODS 50U

/* Commands of the I2C controller */
#define START (6U << 11)
#define WRITE(count) ((1U << 11) | (1U << 8) | (count))	/* it checks that the chip answers */
#define READ(count) ((3U << 11) | (count))
#define READ_LAST ((3U << 11) | (1U << 10) | 1U)
#define STOP (2U << 11)
#define I2C_IS_OVER (1U << 7)
#define I2C_NOT_ANSWERED (1U << 10)

#define MEMORY 0x50U
#define PLACE 0x0123U
#define BYTES 16U

static void switch_pin(void)
{
	uint32_t i;
	uint32_t same = 0U;

	SIGNAL_TO_PIN(SWITCHED_PIN) = SIGNAL_GPIO;
	IO_MUX(SWITCHED_PIN) = MATRIX_AND_INPUT;
	GPIO(0x24U) = 1U << SWITCHED_PIN;
	PIN(SWITCHED_PIN) = BOTH_EDGES;
	take(0U, SOURCE_GPIO, GPIO_INTERRUPT, GPIO_STATUS_CLEAR_ADDRESS, 1U << SWITCHED_PIN, SWITCHES);
	for (i = 1U; i <= SWITCHES; i++) {
		uint32_t high = i & 1U;

		GPIO((high != 0U) ? 0x08U : 0x0cU) = 1U << SWITCHED_PIN;
		wait_for(0U, GPIO_INTERRUPT, i);
		if (((GPIO(0x3cU) >> SWITCHED_PIN) & 1U) == high) {
			same++;
		}
	}
	PIN(SWITCHED_PIN) = 0U;
	print_line(0U, "interrupts of the pin's edges:", cores[0].lines[GPIO_INTERRUPT].count);
	print_line(0U, "levels read as they were written:", same);
}

#ifndef GPIO_ONLY
static uint32_t microseconds(void)
{
	SYSTIMER(0x04U) = 1U << 30;
	while ((SYSTIMER(0x04U) & (1U << 29)) == 0U) {
	}
	return SYSTIMER(0x44U) / 16U;
}

/* 80 MHz / 10 / 256: a period of 32 us, high for a quarter of it */
static void pwm(void)
{
	uint32_t begin;

	PERIPHERAL_CLOCKS |= LEDC_BIT;
	PERIPHERAL_RESETS &= ~LEDC_BIT;
	LEDC(0xd0U) = (1U << 31) | 1U;
	LEDC(0xa0U) = (1U << 25) | (10U << 12) | 8U;
	LEDC(0x04U) = 0U;
	LEDC(0x08U) = 64U << 4;
	LEDC(0x0cU) = 1U << 31;
	LEDC(0x00U) = (1U << 4) | (1U << 2);
	SIGNAL_TO_PIN(PWM_PIN) = SIGNAL_LEDC0;
	IO_MUX(PWM_PIN) = MATRIX_AND_INPUT;
	PIN(PWM_PIN) = RISING;
	take(0U, SOURCE_GPIO, GPIO_INTERRUPT, GPIO_STATUS_CLEAR_ADDRESS, 1U << PWM_PIN, PERIODS + 1U);
	wait_for(0U, GPIO_INTERRUPT, 1U);
	begin = microseconds();
	wait_for(0U, GPIO_INTERRUPT, PERIODS + 1U);
	print_line(0U, "50 periods of the PWM, in units of 100 us:", (microseconds() - begin + 50U) / 100U);
	PIN(PWM_PIN) = 0U;
}

static void i2c_pin(uint32_t pin, uint32_t signal)
{
	GPIO(0x08U) = 1U << pin;
	SIGNAL_TO_PIN(pin) = signal;
	PIN_TO_SIGNAL(signal) = (1U << 7) | pin;
	PIN(pin) = OPEN_DRAIN;
	IO_MUX(pin) = MATRIX_AND_INPUT | PULL_UP;
	GPIO(0x24U) = 1U << pin;
}

/* 40 MHz / 400: 100 kHz */
static void start_i2c(void)
{
	PERIPHERAL_CLOCKS |= I2C0_BIT;
	PERIPHERAL_RESETS &= ~I2C0_BIT;
	i2c_pin(SDA_PIN, SIGNAL_I2C0_SDA);
	i2c_pin(SCL_PIN, SIGNAL_I2C0_SCL);
	I2C(0x54U) = 1U << 21;
	I2C(0x00U) = 199U;
	I2C(0x38U) = (20U << 9) | 178U;
	I2C(0x30U) = 40U;
	I2C(0x34U) = 100U;
	I2C(0x40U) = 199U;
	I2C(0x44U) = 199U;
	I2C(0x48U) = 199U;
	I2C(0x4cU) = 199U;
	I2C(0x04U) = (1U << 8) | (1U << 4) | 3U;
}

static void send_byte(uint32_t value)
{
	I2C(0x1cU) = value;
}

static void run_commands(const uint32_t *commands, uint32_t count)
{
	uint32_t i;

	for (i = 0U; i < count; i++) {
		I2C(0x58U + (4U * i)) = commands[i];
	}
	I2C(0x28U) = I2C_IS_OVER;
	take(0U, SOURCE_I2C0, I2C_INTERRUPT, I2C_CLEAR_ADDRESS, I2C_IS_OVER, 1U);
	I2C(0x04U) |= 1U << 11;
	I2C(0x04U) |= 1U << 5;
	wait_for(0U, I2C_INTERRUPT, 1U);
}

/* Returns whether the chip answered. */
static uint32_t transfer(const uint32_t *commands, uint32_t count)
{
	uint32_t answered;

	run_commands(commands, count);
	answered = ((I2C(0x20U) & I2C_NOT_ANSWERED) == 0U) ? 1U : 0U;
	I2C(0x24U) = I2C_NOT_ANSWERED;
	I2C(0x18U) |= 3U << 12;		/* both FIFOs are empty */
	I2C(0x18U) &= ~(3U << 12);
	return answered;
}

static uint32_t is_there(uint32_t address)
{
	static const uint32_t commands[] = { START, WRITE(1U), STOP };

	send_byte(address << 1);
	return transfer(commands, 3U);
}

static void memory(void)
{
	static const uint32_t write[] = { START, WRITE(3U + BYTES), STOP };
	static const uint32_t read[] = { START, WRITE(3U), START, WRITE(1U), READ(BYTES - 1U), READ_LAST, STOP };
	uint32_t begin;
	uint32_t i;
	uint32_t same = 0U;

	start_i2c();
	print_line(0U, "a chip at 0x51:", is_there(MEMORY + 1U));
	print_line(0U, "a chip at 0x50:", is_there(MEMORY));
	send_byte(MEMORY << 1);
	send_byte(PLACE >> 8);
	send_byte(PLACE & 0xffU);
	for (i = 0U; i < BYTES; i++) {
		send_byte(0xa5U ^ (i * 7U));
	}
	print_line(0U, "16 bytes for the memory:", transfer(write, 3U));
	begin = microseconds();
	print_line(0U, "it answers while it writes them:", is_there(MEMORY));
	while (is_there(MEMORY) == 0U) {
	}
	print_line(0U, "milliseconds until it answers:", (microseconds() - begin + 500U) / 1000U);
	send_byte(MEMORY << 1);
	send_byte(PLACE >> 8);
	send_byte(PLACE & 0xffU);
	send_byte((MEMORY << 1) | 1U);
	run_commands(read, 7U);
	for (i = 0U; i < BYTES; i++) {
		if (I2C(0x1cU) == (0xa5U ^ (i * 7U))) {
			same++;
		}
	}
	print_line(0U, "bytes that come back:", same);
}

/* One conversion on the channel with the number of its attenuation */
static uint32_t convert(uint32_t adc2, uint32_t channel)
{
	uint32_t control = (adc2 != 0U) ? 0x30U : 0x0cU;
	uint32_t value = (1U << 31) | (1U << (19U + channel)) | (1U << 18);

	SENS((adc2 != 0U) ? 0x38U : 0x14U) = 0xe4U;	/* attenuations 0 to 3 on channels 0 to 3 */
	SENS(control) = value;
	SENS(control) = value | (1U << 17);
	while ((SENS(control) & (1U << 16)) == 0U) {
	}
	return SENS(control) & 0xffffU;
}

/* The counts at 850 mV that ESP-IDF 5 works out from the eFuses, each from that of the next attenuation */
static void adc(void)
{
	static const uint32_t bases[] = { 800U, 700U, 800U, 900U };
	static const uint32_t more[] = { 40U, 10U, 20U, 15U };
	uint32_t low = EFUSE_BLOCK2(6U);
	uint32_t high = EFUSE_BLOCK2(7U);
	const uint32_t adc1[] = {
		(low >> 9) & 0xffU, (low >> 17) & 0xffU, ((low >> 25) | (high << 7)) & 0xffU, (high >> 1) & 0xffU
	};
	const uint32_t adc2[] = {
		(high >> 9) & 0xffU, (high >> 17) & 0x7fU, (high >> 24) & 0x7fU, (EFUSE_BLOCK1(5U) >> 26) & 0x3fU
	};
	uint32_t count = 0U;
	uint32_t same = 0U;
	uint32_t i;

	print_line(0U, "version of the calibration:", EFUSE_BLOCK2(4U) & 3U);
	for (i = 4U; i-- > 0U;) {
		count += bases[i] + adc1[i];
		same += (convert(0U, i) == count) ? 1U : 0U;
		same += (convert(1U, i) == (count + more[i] - adc2[i])) ? 1U : 0U;
	}
	print_line(0U, "conversions of 850 mV as the eFuses say:", same);
}
#endif

int main(void)
{
	REGISTER(0x6001f048U) = 0U;	/* the watchdog that guards the start from flash */
	SYSTIMER(0x00U) = 0x40000000U;
	UART(0x78U) = 0x03500000U;	/* 80 MHz / 87: 921600 baud */
	UART(0x14U) = 87U;
	UART(0x24U) = 8U << 10;
	clear(0U);
	switch_pin();
#ifndef GPIO_ONLY
	pwm();
	memory();
	adc();
#endif
	print_text(0U, "S3 end\n");
	return 0;
}
