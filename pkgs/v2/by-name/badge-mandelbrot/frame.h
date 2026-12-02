/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * What the A53 and the two workers share: the request for a frame, which core draws
 * which tile, and the arithmetic of a pixel.
 */
#ifndef MANDELBROT_FRAME_H
#define MANDELBROT_FRAME_H
#include <stdint.h>

/* The shared memory holds the picture, then one byte for each tile's owner. */
#define SURFACE_BYTES	0xb0000
#define OWNER_OFFSET	0xad000
#define FRAME_START	0x324d5246U	/* FRM2 */
#define FRAME_DONE	0x32444e45U	/* END2 */
#define TILE_WIDTH	24U
#define TILE_HEIGHT	32U

/* A worker gets one of these on its console and returns it with its tile count. */
struct frame_request {
	uint32_t magic;
	uint32_t tick;
	uint32_t width;
	uint32_t height;
	uint32_t workers;
	uint32_t reserved;
	uint32_t count;
};

static inline unsigned int tile_count(const struct frame_request *job)
{
	return ((job->width + TILE_WIDTH - 1) / TILE_WIDTH) * (job->height / TILE_HEIGHT);
}

static inline void frame_fence(void)
{
#if defined(__riscv)
	__asm__ volatile("fence iorw, iorw" : : : "memory");
#elif defined(__aarch64__)
	__asm__ volatile("dsb sy" : : : "memory");
#else
	__atomic_thread_fence(__ATOMIC_SEQ_CST);
#endif
}

/*
 * Q12 coordinates around the seahorse valley. Both components are bounded before each
 * multiplication, so every intermediate fits in 32 bits.
 */
static inline unsigned int fractal_escape(int cx, int cy, int limit)
{
	int a = 0;
	int b = 0;
	int k;

	for (k = 0; k < limit; k++) {
		int aa, bb;

		if (a < -8192 || a > 8192 || b < -8192 || b > 8192)
			break;
		aa = a * a;
		bb = b * b;
		if (aa + bb > (4 << 24))
			break;
		b = (a * b >> 11) + cy;
		a = ((aa - bb) >> 12) + cx;
	}
	return k;
}

/* Nine samples a pixel, tinted by the core that drew it. */
static inline uint32_t pixel(int x, int y, const struct frame_request *job, unsigned int owner)
{
	int scale = job->width == 552 ? 1 : 2;
	int unit = 14 - (int)(job->tick / 6 % 8);
	int cx = -3020 + (x * scale - 276) * unit;
	int cy = 555 + (y * scale - 160) * unit;
	unsigned int sum = 0;
	unsigned int v, r, g, b;

	for (int dy = 0; dy < 3; dy++) {
		for (int dx = 0; dx < 3; dx++) {
			unsigned int k = fractal_escape(cx + dx * unit / 3, cy + dy * unit / 3, 192);

			sum += k == 192 ? 53 : 76 + (k * 11U) % 170;
		}
	}
	v = sum / 9;
	r = owner == 0 ? v : v / 3;
	g = owner == 1 ? v : owner == 2 ? v / 2 : v * 2 / 3;
	b = owner == 2 ? v : owner == 1 ? v * 4 / 5 : v / 2;
	return 0xff000000U | r << 16 | g << 8 | b;
}

/*
 * Draw the tiles that belong to core id (0 the A53, 1 the little C906, 2 the big
 * C906) and return how many. With two cores the little one takes a third; with three,
 * the A53 takes four tiles in nine, the big core three and the little core two.
 */
static inline unsigned int draw_share(volatile uint32_t *pixels, const struct frame_request *job,
				      unsigned int id)
{
	volatile uint8_t *owners = (volatile uint8_t *)pixels + OWNER_OFFSET;
	unsigned int cols = (job->width + TILE_WIDTH - 1) / TILE_WIDTH;
	unsigned int tiles = tile_count(job);
	unsigned int count = 0;

	for (unsigned int seq = 0; seq < tiles; seq++) {
		unsigned int slot = seq % 9;
		unsigned int owner = job->workers == 1 ? 0 :
				     job->workers == 2 ? (seq % 3 == 1) :
				     (slot == 2 || slot == 6) ? 1 : (slot % 3 == 1) ? 2 : 0;
		unsigned int tile, x0, y0;

		if (owner != id)
			continue;
		/* Scatter each core's tiles over the picture. */
		tile = seq * 97 % tiles;
		x0 = tile % cols * TILE_WIDTH;
		y0 = tile / cols * TILE_HEIGHT;
#ifdef FRAME_PRIVATE_CACHE
		/*
		 * A worker: neighboring tiles can share a cache line. Compute in private
		 * memory with the cache on, then publish only our pixels with it off.
		 */
		static uint32_t tile_pixels[TILE_HEIGHT][TILE_WIDTH];
		unsigned long cache = cache_private_begin();

		for (unsigned int y = 0; y < TILE_HEIGHT; y++)
			for (unsigned int x = 0; x < TILE_WIDTH && x0 + x < job->width; x++)
				tile_pixels[y][x] = pixel(x0 + x, y0 + y, job, id);
		cache_private_end(cache);
		for (unsigned int y = 0; y < TILE_HEIGHT; y++)
			for (unsigned int x = 0; x < TILE_WIDTH && x0 + x < job->width; x++)
				pixels[(y0 + y) * job->width + x0 + x] = tile_pixels[y][x];
#else
		for (unsigned int y = y0; y < y0 + TILE_HEIGHT; y++)
			for (unsigned int x = x0; x < x0 + TILE_WIDTH && x < job->width; x++)
				pixels[y * job->width + x] = pixel(x, y, job, id);
#endif
		frame_fence();
		owners[tile] = (uint8_t)id;
		count++;
	}
	return count;
}

#endif
