/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */

#include <exec/ports.h>
#include <exec/internal.h>
#include <exec/execbase.h>

MessagePort_t *ExecWaitPort(MessagePort_t *port)
{
	if (!IsMessagePort(port)) 
	{
		return 0;
	}

	Task_t *task = CurrentTask();
	if (!task || task->tc_State == TASK_IDLE) 
	{
		return 0;
	}

	for (;;) 
	{
		uint64_t interrupts = DisableTimerInterrupts();
		Lock(&port->lock);
		if (!port->active) 
		{
			Unlock(&port->lock);
			RestoreTimerInterrupts(interrupts);
			return 0;
		}
		if (port->message_head) 
		{
			Unlock(&port->lock);
			RestoreTimerInterrupts(interrupts);
			return port;
		}

		if (task->tc_WaitObject != port) 
		{
			task->tc_WaitObject = port;
			task->tc_WaitNext   = 0;
			if (port->waiter_tail) 
			{
				port->waiter_tail->tc_WaitNext = task;
			} 
			else 
			{
				port->waiter_head = task;
			}
			port->waiter_tail = task;
		}
		BlockCurrentTask();
		Unlock(&port->lock);
		RestoreTimerInterrupts(interrupts);
		__asm__ volatile("ecall" ::: "memory");
	}
}

