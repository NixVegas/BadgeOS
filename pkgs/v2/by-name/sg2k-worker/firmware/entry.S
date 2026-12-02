/* SPDX-License-Identifier: GPL-2.0-only */
/* Reset lands here, at the worker's vector. */
	.section .text.entry,"ax"
	.option norelax
	.globl _start
_start:
	fence.i
	csrw	mie, zero
	csrci	mstatus, 8
	/* Invalidate the caches and predictors, as the C906 ROM does. */
	li	t0, 0x30013
	csrs	0x7c2, t0
	/* A fault from here on is reported to the driver. */
	lla	t0, sg2k_trap
	csrw	mtvec, t0
	lla	sp, stack_top
#ifdef SG2K_SESSION
	/* A core restarted in place finds .bss as it left it; a preloaded image has none. */
	lla	t0, __bss_start
	lla	t1, __bss_end
1:	beq	t0, t1, 2f
	sd	zero, 0(t0)
	addi	t0, t0, 8
	j	1b
2:
#endif
	lla	a0, _start
	tail	worker_main
