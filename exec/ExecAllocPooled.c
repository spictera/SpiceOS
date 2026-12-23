/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */

#include "memory_internal.h"
#include <exec/internal.h>

void *ExecAllocPooled(void *poolHeader, uint32_t memSize)
{
	if (!poolHeader || memSize == 0)
	{
		return NULL;
	}
	MemPool_t *pool = (MemPool_t *)poolHeader;
	/* Round total allocation up to 16 bytes for CHERI representability */
	size_t aligned_payload = (memSize + 15) & ~((size_t)15);
	size_t total_size = sizeof(PoolChunk_t) + aligned_payload;
	PoolChunk_t *chunk = (PoolChunk_t *)ExecAllocVec(total_size, pool->requirements);
	if (!chunk)
	{
		return NULL;
	}
	chunk->allocSize = memSize;
	ExecAddHead(&pool->puddles, &chunk->node);
	/* Advance past header and set tight hardware capability bounds to exact memSize */
	uint8_t *payload = (uint8_t *)chunk + sizeof(PoolChunk_t);
	return __builtin_cheri_bounds_set_exact(payload, memSize);
}
