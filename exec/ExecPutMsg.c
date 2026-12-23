/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */

#include <exec/ports.h>
#include <exec/internal.h>
#include <exec/execbase.h>

int ExecPutMsg(MessagePort_t *port, Message_t *message)
{
	if (!IsMessagePort(port) || !message) 
	{
		return 0;
	}

	uint64_t interrupts = DisableTimerInterrupts();
	Lock(&port->lock);
	Lock(&message_state_lock);
	if (!port->active || message->queued) 
	{
		Unlock(&message_state_lock);
		Unlock(&port->lock);
		RestoreTimerInterrupts(interrupts);
		return 0;
	}

	if (port->capture_sender_credentials && !ExecCaptureMessageCredentials(message, CurrentTask()))
	{
		Unlock(&message_state_lock);
		Unlock(&port->lock);
		RestoreTimerInterrupts(interrupts);
		return 0;
	}
	message->next = 0;
	message->queued = 1;
	Unlock(&message_state_lock);
	if (port->message_tail) 
	{
		port->message_tail->next = message;
	} 
	else 
	{
		port->message_head = message;
	}
	port->message_tail = message;

	Task_t *waiter = port->waiter_head;
	if (waiter) 
	{
		port->waiter_head = waiter->tc_WaitNext;
		if (!port->waiter_head) 
		{
			port->waiter_tail = 0;
		}
		waiter->tc_WaitNext = 0;
		waiter->tc_WaitObject = 0;
		ExecWakeTask(waiter);
	}
	Unlock(&port->lock);
	RestoreTimerInterrupts(interrupts);
	return 1;
}
