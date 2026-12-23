/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */

#include <exec/ports.h>
#include <exec/internal.h>
#include <exec/execbase.h>

Message_t *ExecGetMsg(MessagePort_t *port)
{
	if (!IsMessagePort(port)) 
	{
		return 0;
	}

	uint64_t interrupts = DisableTimerInterrupts();
	Lock(&port->lock);
	Lock(&message_state_lock);
	Message_t *message = port->active ? port->message_head : 0;
	if (message) 
	{
		if (port->capture_sender_credentials) 
		{
			Task_t *receiver = CurrentTask();
			if (receiver)
				ExecConsumeMessageCredentials(message, receiver);
		}
		port->message_head = message->next;
		if (!port->message_head) 
		{
			port->message_tail = 0;
		}
		message->next = 0;
		message->queued = 0;
	}
	Unlock(&message_state_lock);
	Unlock(&port->lock);
	RestoreTimerInterrupts(interrupts);
	return message;
}

