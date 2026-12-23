/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */

#include <exec/ports.h>
#include <exec/internal.h>
#include <exec/execbase.h>
#include <proto/exec.h>

int ExecReplyMsg(Message_t *message)
{
	if (!message || !message->reply_port) 
	{
		return 0;
	}
	return PutMsg(message->reply_port, message);
}

