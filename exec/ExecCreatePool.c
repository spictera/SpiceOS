/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */

#include "memory_internal.h"
#include <exec/internal.h>

void *ExecCreatePool(uint32_t requirements, uint32_t puddleSize, uint32_t threshSize)
{
	MemPool_t *pool = (MemPool_t *)ExecAllocVec(sizeof(MemPool_t), MEMF_ANY | MEMF_CLEAR);
	if (!pool)
	{
		return NULL;
	}

	ExecNewList(&pool->puddles);
	pool->requirements = requirements;
	pool->puddleSize   = puddleSize;
	pool->threshSize   = threshSize;

	/* Return a capability bounded strictly to the MemPool_t header */
	return __builtin_cheri_bounds_set_exact(pool, sizeof(MemPool_t));
}
