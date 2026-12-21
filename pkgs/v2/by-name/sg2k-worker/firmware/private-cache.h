/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * The C906's data cache, for work on the program's own memory. The transport expects
 * the cache off, so use it around the computation only. What is written inside reaches
 * RAM, and the other cores, when cache_private_end() puts everything back.
 */
#ifndef SG2K_PRIVATE_CACHE_H
#define SG2K_PRIVATE_CACHE_H

/* Returns the cache setting to hand back to cache_private_end(). */
static inline unsigned long cache_private_begin(void)
{
	unsigned long previous;
	unsigned long extensions = 1UL << 22;

	/* mxstatus.THEADISAEE, then mhcr.IE and DE. */
	__asm__ volatile("csrs 0x7c0, %1\n"
			 "csrrs %0, 0x7c1, %2\n"
			 "fence.i"
			 : "=r"(previous) : "r"(extensions), "r"(3UL) : "memory");
	return previous;
}

static inline void cache_private_end(unsigned long previous)
{
	/* th.dcache.ciall, th.sync.i, then the earlier mhcr. */
	__asm__ volatile(".long 0x0030000b\n"
			 ".long 0x01a0000b\n"
			 "csrw 0x7c1, %0\n"
			 "fence iorw, iorw"
			 : : "r"(previous) : "memory");
}

#endif
