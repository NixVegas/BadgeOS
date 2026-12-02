// SPDX-License-Identifier: GPL-2.0-only
/* A worker's part of the frame: draw the tiles the request gives this core. */
#include "worker.h"
#include "private-cache.h"
#define FRAME_PRIVATE_CACHE
#include "frame.h"

_Static_assert(SURFACE_BYTES <= SG2K_SHARED_BYTES, "the picture does not fit the shared memory");

size_t sg2k_worker_message(const volatile uint8_t *input, size_t length,
			   volatile uint8_t *output, size_t capacity)
{
	unsigned int id = sg2k_config(SG2K_TARGET) == SG2K_C906L ? 1 : 2;
	volatile uint32_t *pixels = sg2k_shared();
	struct frame_request job;

	if (length != sizeof(job) || capacity < sizeof(job) || !pixels)
		return 0;
	for (unsigned int i = 0; i < sizeof(job); i++)
		((uint8_t *)&job)[i] = input[i];
	if (job.magic != FRAME_START || job.reserved || job.workers <= id || job.workers > 3 ||
	    !((job.width == 552 && job.height == 320) || (job.width == 276 && job.height == 160)))
		return 0;
	/* The instruction cache; the transport and the published pixels stay uncached. */
	__asm__ volatile("csrsi 0x7c1, 1\n"
			 "fence.i" : : : "memory");
	job.count = draw_share(pixels, &job, id);
	sg2k_fence();
	job.magic = FRAME_DONE;
	for (unsigned int i = 0; i < sizeof(job); i++)
		output[i] = ((uint8_t *)&job)[i];
	return sizeof(job);
}
