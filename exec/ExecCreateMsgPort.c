/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */

#include <exec/ports.h>
#include <exec/types.h>
#include <exec/internal.h>
#include <exec/execbase.h>

MessagePort_t *ExecCreateMsgPort(void)
{
	uint64_t interrupts = DisableTimerInterrupts();
	Lock(&message_port_pool_lock);
	for (size_t i = 0; i < sizeof(message_ports) / sizeof(message_ports[0]); i++) 
	{
		MessagePort_t *port = &message_ports[i];
		if (port->active) 
		{
			continue;
		}
		port->message_head               = 0;
		port->message_tail               = 0;
		port->waiter_head                = 0;
		port->waiter_tail                = 0;
		port->lock                       = 0;
		port->io_request_count           = 0;
		port->capture_sender_credentials = 0;
		port->active                     = 1;

		Unlock(&message_port_pool_lock);
		RestoreTimerInterrupts(interrupts);
		return port;
	}
	Unlock(&message_port_pool_lock);
	RestoreTimerInterrupts(interrupts);
	return 0;
}

