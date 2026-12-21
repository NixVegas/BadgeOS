/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * What a worker program sees of the transport around it. A little-core program runs
 * away from the address it is linked at, so its initialized data cannot hold pointers.
 */
#ifndef SG2K_WORKER_H
#define SG2K_WORKER_H
#include <stddef.h>
#include <stdint.h>
#include "layout.h"

/*
 * Answer one message from Linux: write at most capacity bytes to output and return how
 * many. The transport owns both buffers.
 */
size_t sg2k_worker_message(const volatile uint8_t *input, size_t length,
			   volatile uint8_t *output, size_t capacity);

/* Runs on every pass of the transport's loop. A program may define its own. */
void sg2k_worker_idle(void);

/* The worker's vector, and a word of its configuration block (layout.h). */
extern char _start[];

static inline uint32_t sg2k_config(unsigned int offset)
{
	return *(volatile uint32_t *)((uintptr_t)_start + SG2K_CONFIG + offset);
}

static inline void sg2k_fence(void)
{
	__asm__ volatile("fence iorw, iorw" : : : "memory");
}

/*
 * The memory both workers share with programs under Linux, which map it as
 * /dev/worker-memory: SG2K_SHARED_BYTES of the little core's region, at an offset the
 * build supplies. A big-core program knows that region only when it is built with the
 * little core's vector, SG2K_LITTLE_VECTOR.
 */
#ifndef SG2K_LITTLE_VECTOR
#define SG2K_LITTLE_VECTOR	0
#endif

static inline void *sg2k_shared(void)
{
	uintptr_t little = sg2k_config(SG2K_TARGET) == SG2K_C906L ?
		(uintptr_t)_start : SG2K_LITTLE_VECTOR;

	return little ? (void *)(little + SG2K_SHARED) : NULL;
}

#endif
