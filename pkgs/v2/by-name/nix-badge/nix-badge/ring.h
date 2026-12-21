/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * What the LED ring's program on the little C906 and the LED service agree on. The
 * service puts a frame in the ring's page of the worker's region and sends a request on
 * the "rpmsg-raw" rpmsg service; the worker sends the frame to SPI3 and answers. The
 * page also holds the service's pulse.
 */
#ifndef SG2K_BLING_H
#define SG2K_BLING_H
#include <stdint.h>

/* Offsets in the shared ring page. */
#define BLING_PULSE		0x00	/* the service counts it up while bound, 0 once it lets go */
#define BLING_FRAME		0x1000	/* the frame a request names */
#define BLING_FRAME_MAX		0x1000

/* The pulse's period, and how long the worker waits for it before it shows the alarm. */
#define BLING_PULSE_MS		250
#define BLING_ALARM_MS		1000

/* The SPI clocks a request may ask for, the range nix-badge accepts. */
#define BLING_SPEED_MIN		100000
#define BLING_SPEED_MAX		20000000

#define BLING_REQUEST		0x3144454c	/* LED1 */
#define BLING_REPLY		0x314b4341	/* ACK1 */
#define BLING_SENT		0
#define BLING_NOT_SENT		1

/* A request for a frame of length bytes; the reply's status says whether it went out. */
struct bling_message {
	uint32_t magic;
	uint32_t seq;
	uint32_t length;
	uint32_t speed;
	uint32_t status;
};

#endif
