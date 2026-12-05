#include "memory_internal.h"
#include <exec/internal.h>

void ExecDeletePool(void *poolHeader)
{
	if (!poolHeader)
	{
		return;
	}

	MemPool_t *pool = (MemPool_t *)poolHeader;
	struct Node *node;

	while ((node = ExecRemHead(&pool->puddles)) != NULL)
	{
		/* Node is at offset 0 of PoolChunk_t; recover full AllocVec capability if needed */
		ExecFreeVec(node);
	}

	ExecFreeVec(pool);
}
