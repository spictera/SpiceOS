/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */

#include <exec/io.h>
#include <exec/types.h>
#include <exec/internal.h>
#include <exec/ports.h>
#include <exec/execbase.h>

IORequest_t *ExecCreateIORequest(MessagePort_t *reply_port)
{
	if (!IsMessagePort(reply_port)) 
	{
		return 0;
	}

	uint64_t interrupts = DisableTimerInterrupts();
	Lock(&io_request_pool_lock);
	Lock(&reply_port->lock);
	if (!reply_port->active) 
	{
		Unlock(&reply_port->lock);
		Unlock(&io_request_pool_lock);
		RestoreTimerInterrupts(interrupts);
		return 0;
	}

	for (size_t i = 0; i < sizeof(io_requests) / sizeof(io_requests[0]); i++) 
	{
		if (io_request_allocated[i]) 
		{
			continue;
		}
		IORequest_t *request = &io_requests[i];

		request->message.next       = 0;
		request->message.reply_port = reply_port;
		request->message.payload    = 0;
		request->message.queued     = 0;
		request->device             = 0;
		request->driver             = 0;
		request->command            = 0;
		request->flags              = 0;
		request->error              = 0;
		request->actual             = 0;
		request->length             = 0;
		request->offset             = 0;
		request->data               = 0;

		io_request_allocated[i] = 1;
		reply_port->io_request_count++;

		Unlock(&reply_port->lock);
		Unlock(&io_request_pool_lock);

		RestoreTimerInterrupts(interrupts);

		return request;
	}

	Unlock(&reply_port->lock);
	Unlock(&io_request_pool_lock);
	RestoreTimerInterrupts(interrupts);
	return 0;
}

