// SPDX-License-Identifier: GPL-2.0-only
/*
 * The LED ring's program on the little C906. The boot firmware starts it before Linux,
 * and it drives SPI3 itself: a blue chase of its own whenever SPI3 is clocked and out of
 * reset, until Linux sends frames over rpmsg. If the service's pulse stops, the
 * chase comes back in amber; if the driver lets the ring go, in blue.
 */
#include "worker.h"
#include "ring.h"

/* SPI3, a DesignWare APB SSI: the registers this program uses, and their bits. */
#define SSI			0x041b0000UL
#define SSI_CTRLR0		0x00
#define SSI_ENABLE		0x08
#define SSI_SELECT		0x10
#define SSI_BAUD		0x14
#define SSI_STATUS		0x28
#define SSI_IRQ_MASK		0x2c
#define SSI_DMA			0x4c
#define SSI_DATA		0x60
#define CTRLR0_TRANSMIT		(1U << 8)	/* transmit only */
#define CTRLR0_DFS		0xfU		/* the frame size field, if the SSI has it */
#define CTRLR0_DFS_32_SHIFT	16		/* else the wide one, here */
#define FRAME_8_BITS		7
#define SELECT_FIRST		1U
#define BAUD_MIN		2U
#define BAUD_MAX		65534U
#define STATUS_BUSY		(1U << 0)
#define STATUS_TX_NOT_FULL	(1U << 1)
#define STATUS_TX_EMPTY		(1U << 2)

/* The clock and reset bits SPI3 needs, and where its clock comes from. */
#define CLOCK			0x03002000UL
#define CLOCK_ENABLE_1		0x004
#define CLOCK_APB_SPI3		(1U << 12)
#define CLOCK_ENABLE_3		0x00c
#define CLOCK_SPI		(1U << 6)
#define CLOCK_BYPASS_0		0x030
#define CLOCK_SPI_BYPASS	(1U << 30)	/* the 25 MHz oscillator, not the FPLL */
#define CLOCK_SPI_DIVIDER	0x100
#define DIVIDER_FROM_FIELD	(1U << 3)
#define DIVIDER_SHIFT		16
#define DIVIDER_MASK		0x3fU
#define DIVIDER_DEFAULT		8
#define RESET			0x03003000UL
#define RESET_1			0x004
#define RESET_SPI3		(1U << 11)	/* RST_SPI3, low while held */
#define OSCILLATOR_HZ		25000000U
#define FPLL_BY_DEFAULT_HZ	187500000U

/* The timer counts at the oscillator's rate. A transfer may take this much past its bits. */
#define TIMER_HZ		25000000U
#define TRANSFER_SLACK		(TIMER_HZ / 100)

/*
 * The chase: one of 24 LEDs lit, 20 steps a second, at nix-badge's default SPI clock. A
 * WS2812 bit is eight SPI bits, an LED is green, red and blue, and the latch holds the
 * line low for 320 us.
 */
#define LEDS			24
#define CHASE_HZ		20
#define CHASE_SPEED		6400000U
#define WS2812_ZERO		0x80
#define WS2812_ONE		0xfc
#define LED_BYTES		24
#define GREEN			0
#define RED			8
#define BLUE			16
#define LATCH_BYTES		257
#define LEVEL			16	/* the lit LED's blue, or its red in amber */
#define AMBER_GREEN		4	/* and its green in amber */

static uint8_t chase[LEDS * LED_BYTES + LATCH_BYTES];
static unsigned int step;
static uint64_t next_step;
static uint64_t last_beat;
static uint32_t beat;
static int started;
/* Linux has sent a frame since its driver bound. */
static int linux_frames;

static uint64_t ticks(void)
{
	uint64_t t;

	__asm__ volatile("rdtime %0" : "=r"(t));
	return t;
}

static inline volatile uint32_t *reg(uintptr_t address)
{
	return (volatile uint32_t *)address;
}

static inline volatile uint32_t *ssi(unsigned int offset)
{
	return reg(SSI + offset);
}

static inline volatile uint8_t *page(unsigned int offset)
{
	return (volatile uint8_t *)((uintptr_t)_start + BLING_PAGE + offset);
}

static inline volatile uint32_t *page_word(unsigned int offset)
{
	return (volatile uint32_t *)page(offset);
}

/* VIVO_D8 and D6 are SPI3 MOSI and SCK. VIVO_D5 is the active-high LED gate. */
#define PINMUX_BASE	0x03001000UL
#define XGPIOB_BASE	0x03021000UL
#define LED_GATE	(1U << 16)

static void set_bits(uintptr_t addr, uint32_t mask, uint32_t bits)
{
	uint32_t old = *reg(addr);

	if ((old & mask) != bits)
		*reg(addr) = (old & ~mask) | bits;
}

/* Linux's remoteproc driver holds these resources after it attaches. */
static void start_spi(void)
{
	set_bits(CLOCK + CLOCK_ENABLE_1, CLOCK_APB_SPI3, CLOCK_APB_SPI3);
	set_bits(CLOCK + CLOCK_ENABLE_3, CLOCK_SPI, CLOCK_SPI);
	sg2k_fence();
	set_bits(RESET + RESET_1, RESET_SPI3, RESET_SPI3);
	set_bits(PINMUX_BASE + 0x13c, 7, 5);
	set_bits(PINMUX_BASE + 0x144, 7, 5);
	set_bits(XGPIOB_BASE, LED_GATE, LED_GATE);
	set_bits(XGPIOB_BASE + 4, LED_GATE, LED_GATE);
	set_bits(PINMUX_BASE + 0x148, 7, 3);
	sg2k_fence();
}

/* SPI3's input clock, or 0 while it is gated, held in reset or at a rate not known here. */
static uint32_t spi_rate(void)
{
	uint32_t divider;

	if (!(*reg(CLOCK + CLOCK_ENABLE_1) & CLOCK_APB_SPI3) ||
	    !(*reg(CLOCK + CLOCK_ENABLE_3) & CLOCK_SPI) || !(*reg(RESET + RESET_1) & RESET_SPI3))
		return 0;
	if (*reg(CLOCK + CLOCK_BYPASS_0) & CLOCK_SPI_BYPASS)
		return OSCILLATOR_HZ;
	divider = *reg(CLOCK + CLOCK_SPI_DIVIDER);
	if ((divider & DIVIDER_FROM_FIELD) &&
	    (divider >> DIVIDER_SHIFT & DIVIDER_MASK) != DIVIDER_DEFAULT)
		return 0;
	return FPLL_BY_DEFAULT_HZ;
}

/* Send one frame and wait until it is out. The divider rounds down the clock, as spidev's. */
static int transmit(const volatile uint8_t *data, uint32_t length, uint32_t speed)
{
	uint32_t rate = spi_rate();
	uint32_t divider, frame;
	uint64_t deadline;
	uint32_t i = 0;

	if (!rate)
		return -1;
	divider = ((rate + speed - 1) / speed + 1) & ~1U;
	if (divider < BAUD_MIN || divider > BAUD_MAX)
		return -1;
	deadline = ticks() + (uint64_t)length * 8 * divider * TIMER_HZ / rate + TRANSFER_SLACK;
	*ssi(SSI_ENABLE) = 0;
	*ssi(SSI_IRQ_MASK) = 0;
	*ssi(SSI_DMA) = 0;
	/* An APB SSI has one of two frame size fields; the other reads as zero. */
	*ssi(SSI_CTRLR0) = CTRLR0_DFS;
	frame = *ssi(SSI_CTRLR0) & CTRLR0_DFS ? FRAME_8_BITS : FRAME_8_BITS << CTRLR0_DFS_32_SHIFT;
	*ssi(SSI_CTRLR0) = CTRLR0_TRANSMIT | frame;
	*ssi(SSI_BAUD) = divider;
	*ssi(SSI_SELECT) = SELECT_FIRST;
	*ssi(SSI_ENABLE) = 1;
	sg2k_fence();
	while (i < length) {
		if (*ssi(SSI_STATUS) & STATUS_TX_NOT_FULL)
			*ssi(SSI_DATA) = data[i++];
		else if (ticks() >= deadline)
			goto timeout;
	}
	while ((*ssi(SSI_STATUS) & (STATUS_TX_EMPTY | STATUS_BUSY)) != STATUS_TX_EMPTY)
		if (ticks() >= deadline)
			goto timeout;
	sg2k_fence();
	return 0;
timeout:
	*ssi(SSI_ENABLE) = 0;
	return -1;
}

static void encode(unsigned int led, unsigned int color, uint8_t value)
{
	uint8_t *out = &chase[led * LED_BYTES + color];

	for (int bit = 7; bit >= 0; bit--)
		*out++ = value >> bit & 1 ? WS2812_ONE : WS2812_ZERO;
}

static void show_chase(int alarm)
{
	unsigned int lit = step++ % LEDS;

	for (unsigned int led = 0; led < LEDS; led++) {
		encode(led, GREEN, led == lit && alarm ? AMBER_GREEN : 0);
		encode(led, RED, led == lit && alarm ? LEVEL : 0);
		encode(led, BLUE, led == lit && !alarm ? LEVEL : 0);
	}
	transmit(chase, sizeof(chase), CHASE_SPEED);
}

/* Runs on every pass of the transport, and while it waits for Linux. */
void sg2k_worker_idle(void)
{
	uint64_t now = ticks();
	uint32_t pulse;
	int alarm;

	/* The region holds whatever the last boot left there. */
	if (!started) {
		start_spi();
		*page_word(BLING_PULSE) = 0;
		started = 1;
	}
	pulse = *page_word(BLING_PULSE);
	if (pulse != beat) {
		beat = pulse;
		last_beat = now;
	}
	if (!pulse)
		linux_frames = 0;
	alarm = pulse && now - last_beat > (uint64_t)TIMER_HZ * BLING_ALARM_MS / 1000;
	if ((linux_frames && !alarm) || now < next_step)
		return;
	next_step = now + TIMER_HZ / CHASE_HZ;
	show_chase(alarm);
}

size_t sg2k_worker_message(const volatile uint8_t *input, size_t length,
			   volatile uint8_t *output, size_t capacity)
{
	struct bling_message msg;

	if (length != sizeof(msg) || capacity < sizeof(msg))
		return 0;
	for (size_t i = 0; i < sizeof(msg); i++)
		((uint8_t *)&msg)[i] = input[i];
	if (msg.magic != BLING_REQUEST)
		return 0;
	msg.magic = BLING_REPLY;
	msg.status = BLING_NOT_SENT;
	if (!msg.length)
		msg.status = BLING_SENT;
	else if (msg.length <= BLING_FRAME_MAX && msg.speed >= BLING_SPEED_MIN &&
	    msg.speed <= BLING_SPEED_MAX) {
		sg2k_fence();
		if (!transmit(page(BLING_FRAME), msg.length, msg.speed)) {
			msg.status = BLING_SENT;
			linux_frames = 1;
		}
	}
	for (size_t i = 0; i < sizeof(msg); i++)
		output[i] = ((uint8_t *)&msg)[i];
	return sizeof(msg);
}
