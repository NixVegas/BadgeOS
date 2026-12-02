// SPDX-License-Identifier: GPL-2.0-only
/* The default worker program: every message comes back as it was sent. */
#include "worker.h"

size_t sg2k_worker_message(const volatile uint8_t *input, size_t length,
			   volatile uint8_t *output, size_t capacity)
{
	if (length > capacity)
		return 0;
	for (size_t i = 0; i < length; i++)
		output[i] = input[i];
	return length;
}
