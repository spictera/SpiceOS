/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */

#include <exec/ports.h>
#include <exec/types.h>
#include <exec/internal.h>

int IsMessagePort(const MessagePort_t *port)
{
	if (!port || !__builtin_cheri_tag_get(port)) 
	{
		return 0;
	}
	uint64_t address = __builtin_cheri_address_get(port);
	for (size_t i = 0; i < sizeof(message_ports) / sizeof(message_ports[0]); i++) 
	{
		if (address == __builtin_cheri_address_get(&message_ports[i])) 
		{
			return 1;
		}
	}
	return 0;
}

