/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * A program's side of a worker session (sg2k-workerctl session): it holds a C906
 * worker, with its own program on it, for as long as it keeps the descriptor open.
 */
#ifndef SG2K_WORKER_SESSION_H
#define SG2K_WORKER_SESSION_H
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/un.h>
#include <termios.h>
#include <unistd.h>

/* Say a line to the service and expect its answer. */
static inline int sg2k_worker_ask(int fd, const char *line, const char *answer)
{
	char reply[16];
	size_t want = strlen(answer), have = 0;

	if (send(fd, line, strlen(line), MSG_NOSIGNAL) < 0)
		return 0;
	while (have < want) {
		ssize_t n = read(fd, reply + have, want - have);

		if (n < 0 && errno == EINTR)
			continue;
		if (n <= 0)
			return 0;
		have += n;
	}
	return !memcmp(reply, answer, want);
}

/*
 * Take the worker "c906l" or "c906b", stopped, with an installed program selected,
 * like "sophgo/c906-rpmsg.elf". Returns a descriptor, or -1 when the worker is absent
 * or in use. The caller may now fill memory the program expects to find.
 *
 * Each step that can fail says so, because a program that cannot have a core should say
 * which step refused it rather than only that it did. The service's own reasons go to
 * its journal, so the last message points there.
 */
static inline int sg2k_worker_hold(const char *core, const char *firmware)
{
	struct sockaddr_un address = { .sun_family = AF_UNIX, .sun_path = "/run/sg2k-worker.sock" };
	struct timeval patience = { .tv_sec = 15 };
	char request[160];
	int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);

	if (fd < 0) {
		fprintf(stderr, "sg2k-worker: no socket for a worker session: %s\n",
			strerror(errno));
		return -1;
	}
	snprintf(request, sizeof(request), "%s %s\n", core, firmware);
	if (setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &patience, sizeof(patience))) {
		fprintf(stderr, "sg2k-worker: cannot set the session timeout: %s\n",
			strerror(errno));
		close(fd);
		return -1;
	}
	if (connect(fd, (struct sockaddr *)&address, sizeof(address))) {
		fprintf(stderr, "sg2k-worker: cannot reach the worker service on %s: %s\n",
			address.sun_path, strerror(errno));
		close(fd);
		return -1;
	}
	if (!sg2k_worker_ask(fd, request, "held\n")) {
		fprintf(stderr, "sg2k-worker: %s was not handed over within 15 seconds;"
			" the worker service's log says why\n", core);
		close(fd);
		return -1;
	}
	return fd;
}

/*
 * Start a held worker and open its console, /dev/worker-<core>, raw. Returns the
 * console, or -1. Closing the session's descriptor, or exiting, gives the worker back
 * as it was found.
 */
static inline int sg2k_worker_start(int session, const char *core)
{
	struct termios tty;
	char path[32];
	int fd;

	if (!sg2k_worker_ask(session, "go\n", "ready\n")) {
		fprintf(stderr, "sg2k-worker: %s did not start its program;"
			" the worker service's log says why\n", core);
		return -1;
	}
	snprintf(path, sizeof(path), "/dev/worker-%s", core);
	fd = open(path, O_RDWR | O_NOCTTY | O_NONBLOCK | O_CLOEXEC);
	if (fd < 0) {
		fprintf(stderr, "sg2k-worker: cannot open %s: %s\n", path, strerror(errno));
		return -1;
	}
	if (!tcgetattr(fd, &tty)) {
		cfmakeraw(&tty);
		if (!tcsetattr(fd, TCSANOW, &tty) && !tcflush(fd, TCIFLUSH))
			return fd;
	}
	fprintf(stderr, "sg2k-worker: cannot put %s in raw mode: %s\n", path, strerror(errno));
	close(fd);
	return -1;
}

/* Read a worker's reply of size bytes from its console, waiting timeout_ms for each part. */
static inline int sg2k_worker_read(int fd, void *reply, size_t size, int timeout_ms)
{
	size_t have = 0;

	while (have < size) {
		struct pollfd p = { .fd = fd, .events = POLLIN };
		int ready = poll(&p, 1, timeout_ms);
		ssize_t n;

		if (ready < 0 && errno == EINTR)
			continue;
		if (ready != 1 || !(p.revents & POLLIN))
			return -1;
		n = read(fd, (char *)reply + have, size - have);
		if (n < 0 && (errno == EINTR || errno == EAGAIN))
			continue;
		if (n <= 0)
			return -1;
		have += n;
	}
	return 0;
}

#endif
