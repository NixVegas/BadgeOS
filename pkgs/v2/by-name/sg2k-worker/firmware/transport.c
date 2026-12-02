// SPDX-License-Identifier: GPL-2.0-only
/*
 * The rpmsg transport around a worker program: one virtio device whose two rings sit in
 * the worker's own region, with the mailbox for doorbells. It runs with the C906's data
 * cache off, so every load and store reaches the memory Linux sees.
 */
#include <stddef.h>
#include <stdint.h>
#include "worker.h"

#define QUEUE_SIZE	16
#define RING_ALIGN	4096
#define BUFFER_SIZE	512
#define HEADER_SIZE	16
#define SERVICE		1024
#define NS_ENDPOINT	53

/* From the remoteproc resource table and virtio. */
#define RSC_VDEV		3
#define VIRTIO_ID_RPMSG		7
#define VIRTIO_RPMSG_F_NS	1
#define VIRTIO_DRIVER_OK	4

struct ring_resource {
	uint32_t da;
	uint32_t align;
	uint32_t num;
	uint32_t notify;
	uint32_t reserved;
};

struct resources {
	uint32_t version;
	uint32_t count;
	uint32_t reserved[2];
	uint32_t offset;
	uint32_t type;
	uint32_t id;
	uint32_t notify;
	uint32_t features;
	uint32_t negotiated;
	uint32_t config_len;
	uint8_t status;
	uint8_t rings;
	uint8_t pad[2];
	struct ring_resource ring[2];
};

/* The driver fills in where it put the rings, and the status as virtio comes up. */
static volatile struct resources table __attribute__((section(".resource_table"), used)) = {
	.version = 1,
	.count = 1,
	.offset = offsetof(struct resources, type),
	.type = RSC_VDEV,
	.id = VIRTIO_ID_RPMSG,
	.features = VIRTIO_RPMSG_F_NS,
	.rings = 2,
	.ring = {
		{ UINT32_MAX, RING_ALIGN, QUEUE_SIZE, 0, 0 },
		{ UINT32_MAX, RING_ALIGN, QUEUE_SIZE, 0, 0 },
	},
};

struct desc {
	uint64_t addr;
	uint32_t len;
	uint16_t flags;
	uint16_t next;
};

struct avail {
	uint16_t flags;
	uint16_t idx;
	uint16_t ring[QUEUE_SIZE];
};

struct used_entry {
	uint32_t id;
	uint32_t len;
};

struct used {
	uint16_t flags;
	uint16_t idx;
	struct used_entry ring[QUEUE_SIZE];
};

struct queue {
	volatile struct desc *desc;
	volatile struct avail *avail;
	volatile struct used *used;
	uint16_t consumed;
};

struct message {
	uint32_t src;
	uint32_t dst;
	uint32_t reserved;
	uint16_t len;
	uint16_t flags;
	uint8_t data[BUFFER_SIZE - HEADER_SIZE];
};

struct announcement {
	char name[32];
	uint32_t addr;
	uint32_t flags;
};

/* The build names the service; Linux gives rpmsg-tty a console, /dev/ttyRPMSG*. */
static const struct announcement announce = { SG2K_SERVICE_NAME, SERVICE, 0 };

__attribute__((weak)) void sg2k_worker_idle(void)
{
}

static inline volatile uint32_t *word(uintptr_t base, unsigned int offset)
{
	return (volatile uint32_t *)(base + SG2K_CONFIG + offset);
}

static inline volatile uint8_t *mbox(unsigned int offset)
{
	return (volatile uint8_t *)(uintptr_t)(SG2K_MBOX + offset);
}

#ifdef SG2K_SESSION
static inline volatile uint64_t *wide(uintptr_t base, unsigned int offset)
{
	return (volatile uint64_t *)(base + SG2K_CONFIG + offset);
}

static uint32_t active_session;

static uint64_t tick(void)
{
	uint64_t t;

	__asm__ volatile("rdtime %0" : "=r"(t));
	return t;
}

/* Show the driver we are alive, and see whether it still wants this session. */
static int transport_active(uintptr_t base)
{
	*wide(base, SG2K_ALIVE) = tick();
	sg2k_fence();
	return *word(base, SG2K_REQUEST) == active_session;
}
#else
static int transport_active(uintptr_t base)
{
	(void)base;
	return 1;
}
#endif

static void open_queue(struct queue *q, uintptr_t addr)
{
	q->desc = (volatile struct desc *)addr;
	q->avail = (volatile struct avail *)(addr + QUEUE_SIZE * sizeof(struct desc));
	q->used = (volatile struct used *)(addr + RING_ALIGN);
	q->consumed = 0;
}

/* The next buffer Linux made available. */
static volatile struct message *next(struct queue *q, uint16_t *slot, uint32_t *length)
{
	uint16_t index;
	volatile struct desc *d;

	if (q->consumed == q->avail->idx)
		return NULL;
	sg2k_fence();
	index = q->avail->ring[q->consumed % QUEUE_SIZE];
	if (index >= QUEUE_SIZE)
		return NULL;
	d = &q->desc[index];
	*slot = index;
	*length = d->len;
	return (volatile struct message *)(uintptr_t)d->addr;
}

static void finish(struct queue *q, uint16_t slot, uint32_t length)
{
	volatile struct used_entry *e = &q->used->ring[q->consumed % QUEUE_SIZE];

	e->id = slot;
	e->len = length;
	sg2k_fence();
	q->used->idx = ++q->consumed;
	sg2k_fence();
}

static void notify_host(uintptr_t base, unsigned int channel)
{
	unsigned int bit = 1U << channel;

	/* Wait until Linux, on the A53 (core 0), has taken the last message from this channel. */
	while (*mbox(SG2K_MBOX_PENDING) & bit)
		if (!transport_active(base))
			return;
	*(volatile uint64_t *)(uintptr_t)(SG2K_MBOX + SG2K_MBOX_SLOTS + 8 * channel) = SG2K_MSG_KICK;
	sg2k_fence();
	*mbox(SG2K_MBOX_RING) = bit;
	sg2k_fence();
}

static void run_transport(uintptr_t base)
{
	struct queue rx, tx;
	uint16_t rx_id = 0, tx_id = 0;
	uint32_t rx_size, tx_size;
	int announced = 0;
	unsigned int target = *word(base, SG2K_TARGET);
	unsigned int from_host = *word(base, SG2K_FROM_HOST);
	unsigned int to_host = *word(base, SG2K_TO_HOST);
	unsigned int bit = 1U << from_host;

	while (!(table.status & VIRTIO_DRIVER_OK)) {
		if (!transport_active(base))
			return;
		sg2k_worker_idle();
	}
	sg2k_fence();
	open_queue(&rx, table.ring[0].da);
	open_queue(&tx, table.ring[1].da);
	while (rx.avail->idx != QUEUE_SIZE) {
		if (!transport_active(base))
			return;
		sg2k_worker_idle();
	}
	sg2k_fence();
	for (;;) {
		volatile struct message *out, *in;
		unsigned int i, len;
		uint32_t dst, sender = SERVICE;

		if (!transport_active(base))
			return;
		sg2k_worker_idle();

		/* Linux rings one channel for each worker; acknowledge it on our side. */
		if (*mbox(SG2K_MBOX_PENDING + 16 * target) & bit) {
			*mbox(SG2K_MBOX_CLEAR + 16 * target) = bit;
			*mbox(SG2K_MBOX_ENABLE + 4 * target) &= ~bit;
			sg2k_fence();
		}
		out = next(&rx, &rx_id, &rx_size);
		if (!out)
			continue;
		if (!announced) {
			len = sizeof(announce);
			if (rx_size < HEADER_SIZE + len)
				continue;
			for (i = 0; i < len; i++)
				out->data[i] = ((const uint8_t *)&announce)[i];
			dst = NS_ENDPOINT;
			announced = 1;
		} else {
			size_t capacity = rx_size - HEADER_SIZE;
			size_t reply;

			in = next(&tx, &tx_id, &tx_size);
			if (!in)
				continue;
			len = in->len;
			sender = in->dst;
			if (sender != SERVICE || len > tx_size - HEADER_SIZE || len > capacity) {
				finish(&tx, tx_id, 0);
				notify_host(base, to_host);
				continue;
			}
			dst = in->src;
			reply = sg2k_worker_message(in->data, len, out->data, capacity);
			len = reply <= capacity ? reply : 0;
			finish(&tx, tx_id, 0);
		}
		out->src = sender;
		out->dst = dst;
		out->reserved = 0;
		out->len = len;
		out->flags = 0;
		finish(&rx, rx_id, HEADER_SIZE + len);
		notify_host(base, to_host);
	}
}

void worker_main(uintptr_t base)
{
#ifdef SG2K_SESSION
	*word(base, SG2K_REQUEST) = 0;
	*word(base, SG2K_ACK) = 0;
	sg2k_fence();
	*word(base, SG2K_SIGNATURE) = SG2K_SIGNATURE_VALUE;
	for (;;) {
		*wide(base, SG2K_ALIVE) = tick();
		sg2k_worker_idle();
		active_session = *word(base, SG2K_REQUEST);
		sg2k_fence();
		if (!active_session)
			continue;
		*word(base, SG2K_ACK) = active_session;
		sg2k_fence();
		run_transport(base);
		sg2k_fence();
		*word(base, SG2K_ACK) = 0;
		sg2k_fence();
	}
#else
	run_transport(base);
#endif
}
