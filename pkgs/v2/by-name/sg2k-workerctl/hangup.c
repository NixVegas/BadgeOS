// SPDX-License-Identifier: GPL-2.0-only
/* sg2k-worker-hangup TTY: hang the terminal up for every program that has it open. */
#include <fcntl.h>
#include <sys/ioctl.h>

int main(int argc, char **argv)
{
	int fd = argc == 2 ? open(argv[1], O_RDWR | O_NOCTTY | O_NONBLOCK) : -1;

	return fd < 0 || ioctl(fd, TIOCVHANGUP) != 0;
}
