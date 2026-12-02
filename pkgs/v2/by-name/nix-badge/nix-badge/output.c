// SPDX-License-Identifier: GPL-2.0-only
/* Exchange frame descriptors over rpmsg and keep the ring's heartbeat in its shared page. */
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>
#include "ring.h"

static volatile uint32_t *page;
static pthread_t pulse;
static atomic_bool running;
static uint32_t sequence;

static void *heartbeat(void *unused)
{
	const struct timespec interval = { .tv_nsec = BLING_PULSE_MS * 1000000L };
	uint32_t beat = 0;
	(void)unused;
	while (atomic_load(&running)) {
		if (!++beat)
			beat++;
		page[BLING_PULSE / 4] = beat;
		nanosleep(&interval, NULL);
	}
	return NULL;
}

/* How long a request waits for its reply, and how long it sleeps between reads. */
#define REPLY_MS	500
#define RETRY_MS	1

/*
 * ring_write's answer for an endpoint that has been closed under us, which is what a
 * borrow of the little core looks like from here. The caller stops rather than fails.
 */
#define RING_GONE	1

/* Tell a closed endpoint from a worker that is there and will not answer. */
static int closed(void)
{
	return errno == EPIPE || errno == ENODEV || errno == ECONNRESET ? RING_GONE : -1;
}

/*
 * A zero-length request drains an earlier holder's frame before reusing the page.
 *
 * The reply is waited for by reading the endpoint, which ring_open has already put in
 * non-blocking mode, and sleeping between reads. poll() must not be used here: on an
 * rpmsg character device it queues the caller on a wait queue that belongs to the
 * transport rather than to the open file, and the transport is freed as soon as the
 * worker is stopped. Nothing can order this program against the stops it does not ask
 * for -- a crash recovery, a module unload, a reboot -- so it never registers at all.
 */
static int request(int fd, uint32_t length, uint32_t speed)
{
	const struct timespec step = { .tv_nsec = RETRY_MS * 1000000L };
	struct bling_message reply;
	if (!++sequence)
		sequence++;
	struct bling_message msg = {
		.magic = BLING_REQUEST, .seq = sequence, .length = length, .speed = speed,
	};
	atomic_thread_fence(memory_order_seq_cst);
	if (write(fd, &msg, sizeof(msg)) != sizeof(msg))
		return closed();
	for (unsigned waited = 0; waited <= REPLY_MS; waited += RETRY_MS) {
		ssize_t n = read(fd, &reply, sizeof(reply));

		if (n == (ssize_t)sizeof(reply)) {
			if (reply.magic == BLING_REPLY && reply.seq == sequence &&
			    reply.length == length)
				return reply.status == BLING_SENT ? 0 : -1;
			continue; /* a reply to a request this one has replaced */
		}
		if (n == 0)
			return RING_GONE;
		if (n > 0)
			return -1;
		if (errno != EAGAIN && errno != EINTR)
			return closed();
		nanosleep(&step, NULL);
	}
	return -1;
}

int ring_open(int fd)
{
	int mem = open("/dev/bling-memory", O_RDWR | O_CLOEXEC);
	if (mem < 0)
		return -1;
	page = mmap(NULL, BLING_FRAME + BLING_FRAME_MAX, PROT_READ | PROT_WRITE,
		    MAP_SHARED, mem, 0);
	close(mem);
	if (page == MAP_FAILED)
		return -1;
	if (fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK) >= 0 && !request(fd, 0, 0)) {
		atomic_store(&running, 1);
		if (!pthread_create(&pulse, NULL, heartbeat, NULL))
			return 0;
		atomic_store(&running, 0);
	}
	munmap((void *)page, BLING_FRAME + BLING_FRAME_MAX);
	return -1;
}

/* 0 once the worker has sent the frame, RING_GONE if the endpoint has closed, else -1. */
int ring_write(int fd, const uint8_t *frame, size_t length, uint32_t speed)
{
	if (!length || length > BLING_FRAME_MAX || speed < BLING_SPEED_MIN || speed > BLING_SPEED_MAX)
		return -1;
	memcpy((uint8_t *)page + BLING_FRAME, frame, length);
	return request(fd, length, speed);
}

void ring_close(void)
{
	atomic_store(&running, 0);
	pthread_join(pulse, NULL);
	page[BLING_PULSE / 4] = 0;
	munmap((void *)page, BLING_FRAME + BLING_FRAME_MAX);
}
