/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * What a worker and the kernel's driver agree on: where things sit above the worker's
 * vector, and how the two use the mailbox. Plain numbers, for C, assembly and the
 * linker script.
 */
#ifndef SG2K_LAYOUT_H
#define SG2K_LAYOUT_H

/* The cores' numbers in the mailbox; the A53 is 0. */
#define SG2K_C906B		1
#define SG2K_C906L		2

/* A preloaded program's resource table, and its identity word, SG2K_SIGNATURE_VALUE. */
#define SG2K_TABLE		0x1000
#define SG2K_IDENT		0x1080

/* The program ends below the configuration block; the two vrings follow it. */
#define SG2K_CONFIG		0x7f000

/* The configuration block's words, as offsets into it. The driver writes these. */
#define SG2K_MAGIC		0x00
#define SG2K_MAGIC_VALUE	0x53474931	/* SGI1 */
#define SG2K_TARGET		0x04	/* this core's number in the mailbox */
#define SG2K_FROM_HOST		0x08	/* the channel the host rings us on */
#define SG2K_TO_HOST		0x0c	/* the channel we ring the host on */

/* A worker that traps leaves the cause here. */
#define SG2K_TRAP_CAUSE		0x20
#define SG2K_TRAP_PC		0x28
#define SG2K_TRAP_VALUE		0x30

/* A session: the driver asks with a number and the worker acknowledges with it. */
#define SG2K_SIGNATURE		0x80
#define SG2K_SIGNATURE_VALUE	0x31444c43	/* CLD1 */
#define SG2K_ALIVE		0x90
#define SG2K_REQUEST		0x98
#define SG2K_ACK		0x9c

/*
 * The mailbox: for each core a byte that enables its doorbells, one that clears them
 * and one that shows them pending, then a byte that rings any of them and an 8-byte
 * slot for each of the eight channels.
 */
#define SG2K_MBOX		0x01900000
#define SG2K_MBOX_ENABLE	0x00	/* + 4 * core */
#define SG2K_MBOX_CLEAR		0x10	/* + 16 * core */
#define SG2K_MBOX_PENDING	0x18	/* + 16 * core */
#define SG2K_MBOX_RING		0x60
#define SG2K_MBOX_SLOTS		0x400	/* + 8 * channel */

/* What a worker puts in its slot. */
#define SG2K_MSG_KICK		3
#define SG2K_MSG_TRAP		0x43525348

#endif
