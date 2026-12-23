/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */

#ifndef _PORTS_H
#define _PORTS_H

#include <exec/types.h>

typedef struct MessagePort MessagePort_t;

typedef struct Message {
	struct Message *next;
	MessagePort_t *reply_port;
	void *payload;
	uint8_t queued;
} Message_t;

struct MessagePort {
	Message_t *message_head;
	Message_t *message_tail;
	Task_t    *waiter_head;
	Task_t    *waiter_tail;
	volatile uint32_t lock;
	uint32_t io_request_count;
	uint8_t active;
	/* Set before publishing a port whose receiver authenticates senders. */
	uint8_t capture_sender_credentials;
};

#endif
