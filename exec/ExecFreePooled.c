/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */

#include "memory_internal.h"
#include <exec/internal.h>

void ExecFreePooled(void *poolHeader, void *memory, uint32_t memSize)
{
	(void)memSize;
	if (!poolHeader || !memory)
	{
		return;
	}

	MemPool_t *pool = (MemPool_t *)poolHeader;
	uint64_t target_addr = (uint64_t)__builtin_cheri_address_get(memory);
	for (struct Node *n = pool->puddles.lh_Head; n->ln_Succ != NULL; n = n->ln_Succ)
	{
		PoolChunk_t *chunk = (PoolChunk_t *)n;
		uint64_t payload_addr = (uint64_t)__builtin_cheri_address_get(chunk) + sizeof(PoolChunk_t);
		if (payload_addr == target_addr)
		{
			ExecRemove(&chunk->node);
			ExecFreeVec(chunk);
			return;
		}
	}
}
