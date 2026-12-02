/* SPDX-License-Identifier: GPL-2.0-only */
/* A trap is the end of the program: leave the cause for the driver and tell it. */
#include "layout.h"

	.section .text,"ax"
	.balign 4
	.globl sg2k_trap
sg2k_trap:
	csrw	mie, zero
	/*
	 * A trap inside cache_private_begin(): write the data cache back and turn it off,
	 * so that the words below reach the memory the driver reads.
	 */
	csrr	t1, 0x7c1
	andi	t1, t1, 2
	beqz	t1, 1f
	.long	0x0030000b	/* th.dcache.ciall */
	csrci	0x7c1, 2
1:	lla	t0, _start
	li	t1, SG2K_CONFIG
	add	t0, t0, t1
	csrr	t1, mcause
	sd	t1, SG2K_TRAP_CAUSE(t0)
	csrr	t1, mepc
	sd	t1, SG2K_TRAP_PC(t0)
	csrr	t1, mtval
	sd	t1, SG2K_TRAP_VALUE(t0)
	fence	iorw, iorw
	/* Before the driver has configured the worker there is nobody to tell. */
	lw	t1, SG2K_MAGIC(t0)
	li	t2, SG2K_MAGIC_VALUE
	bne	t1, t2, 2f
	lw	t1, SG2K_TO_HOST(t0)
	li	t2, 1
	sll	t2, t2, t1
	li	t3, SG2K_MBOX
	/* Wait until the A53 (core 0) has taken the last message from this channel. */
1:	lbu	t5, SG2K_MBOX_PENDING(t3)
	and	t5, t5, t2
	bnez	t5, 1b
	slli	t1, t1, 3
	add	t1, t1, t3
	li	t5, SG2K_MSG_TRAP
	sd	t5, SG2K_MBOX_SLOTS(t1)
	fence	iorw, iorw
	sb	t2, SG2K_MBOX_RING(t3)
	fence	iorw, iorw
2:	wfi
	j	2b
