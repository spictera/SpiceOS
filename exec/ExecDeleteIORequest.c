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

int ExecDeleteIORequest(IORequest_t *request)
{
	if (!request) 
	{
		return 0;
	}

	uint64_t interrupts = DisableTimerInterrupts();
	Lock(&io_request_pool_lock);
	for (size_t i = 0; i < sizeof(io_requests) / sizeof(io_requests[0]); i++) 
	{
		if (request != &io_requests[i] || !io_request_allocated[i]) 
		{
			continue;
		}

		MessagePort_t *reply_port = request->message.reply_port;
		if (!IsMessagePort(reply_port)) 
		{
			Unlock(&io_request_pool_lock);
			RestoreTimerInterrupts(interrupts);
			return 0;
		}
		Lock(&message_state_lock);
		int queued = request->message.queued;
		Unlock(&message_state_lock);
		if (queued) 
		{
			Unlock(&io_request_pool_lock);
			RestoreTimerInterrupts(interrupts);
			return 0;
		}
		Lock(&reply_port->lock);
		if (!reply_port->active || reply_port->io_request_count == 0) 
		{
			Unlock(&reply_port->lock);
			Unlock(&io_request_pool_lock);
			RestoreTimerInterrupts(interrupts);
			return 0;
		}

		reply_port->io_request_count--;
		io_request_allocated[i] = 0;
		request->message.reply_port = 0;

		Unlock(&reply_port->lock);
		Unlock(&io_request_pool_lock);
		RestoreTimerInterrupts(interrupts);
		return 1;
	}
	Unlock(&io_request_pool_lock);
	RestoreTimerInterrupts(interrupts);
	return 0;
}

