/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */

#include "memory_internal.h"
int ExecRemMemList(ExecMemList_t *handle)
{
	uint64_t state = ExecMemoryEnter();
	ExecMemList_t *r = ExecMemoryResolveList(handle);
	if (!r || !r->attached) 
	{ 
		ExecMemoryLeave(state); 
		return 0; 
	}
	/* Empty slabs are returned immediately, so any non-free page is live. */
	for (uint32_t p = r->first_page; p < r->first_page + r->pages; p++) 
	{
		if (ExecMemoryPages[p].state != MEM_PAGE_FREE) 
		{ 
			ExecMemoryLeave(state); 
			return 0; 
		}
	}
	ExecMemList_t **link = &ExecMemoryLists;
	while (*link && *link != r) link = &(*link)->next;
	if (!*link) 
	{ 
		ExecMemoryLeave(state); 
		return 0; 
	}
	*link = r->next;
	r->next = NULL;
	r->attached = 0;
	for (uint32_t p = r->first_page; p < r->first_page + r->pages; p++)
		ExecMemoryResetPage(&ExecMemoryPages[p], MEM_PAGE_OFFLINE, 0, 0);
	ExecMemoryPublishRegions();
	ExecMemoryLeave(state);
	return 1;
}
