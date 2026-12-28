/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */

#include "memory_internal.h"
void *ExecMemoryAllocate(size_t bytes, uint32_t flags, uint8_t kind)
{
	if (!bytes || flags & ~MEM_ALLOC_FLAGS || bytes > EXEC_MEMORY_MAX_PAGES * (size_t)EXEC_MEMORY_PAGE_SIZE) 
		return NULL;
	size_t bounded = MemRepresentable(bytes);
	if (bounded < bytes || bounded > EXEC_MEMORY_MAX_PAGES * (size_t)EXEC_MEMORY_PAGE_SIZE) 
		return NULL;
	void *result = NULL;
	uint32_t initializing=MEM_INVALID_PAGE;
	for (ExecMemList_t *r = ExecMemoryLists; r && !result; r = r->next) 
	{
		if (!ExecMemoryMatches(r, flags)) continue;
		if (bounded <= ExecMemoryClasses[MEM_CLASS_COUNT - 1]) 
		{
			/* Slab allocations use only their size-class lock. */
			result = ExecSlabAllocate(r, bytes, bounded, kind);
			if (result) continue;
			/* Descriptor exhaustion or a region smaller than a slab must not
			 * hide otherwise allocatable pages. Fall back to a page run. */
		}
		uint64_t state = ExecMemoryEnter();
		uint32_t pages = (bounded + EXEC_MEMORY_PAGE_SIZE - 1) / EXEC_MEMORY_PAGE_SIZE;
		uint32_t page = ExecMemoryClaimPages(r, pages, MemAlignmentMask(bounded), MEM_INVALID_PAGE);
		if (page == MEM_INVALID_PAGE) 
		{
			ExecMemoryLeave(state);
			continue;
		}
		result = ExecMemoryMapPhysical(r, page, pages, bounded);
		if (!result) 
		{ 
			ExecMemoryReleasePages(page); 
			ExecMemoryLeave(state);
			continue; 
		}
		ExecMemoryPages[page].state=MEM_PAGE_INITIALIZING;
		initializing=page;
		ExecMemoryPages[page].requested = bytes;
		ExecMemoryPages[page].bounded = bounded;
		ExecMemoryPages[page].kind = kind;
		ExecMemoryLeave(state);
	}
	if(initializing!=MEM_INVALID_PAGE)
	{
		/* The run remains reserved and cannot be freed/reused while zeroing.
		 * Do not hold the shared heap lock or disable IRQs for megabytes. */
		ExecMemoryZero(result,bounded);
		uint64_t state=ExecMemoryEnter();
		ExecMemoryPages[initializing].state=MEM_PAGE_HEAD;
		ExecMemoryLeave(state);
	}
	return result;
}
int ExecMemoryFree(void *p, size_t bytes, uint8_t kind)
{
	if (!p) return 1;
	if (!MemTagged(p)) return 0;
	uint64_t address = MemAddress(p);
	ExecMemList_t *r = ExecMemoryFindRegion(address);
	if (!r) return 0;
	uint32_t page = (address - ExecMemoryBase) / EXEC_MEMORY_PAGE_SIZE;
	MemoryPage *meta = &ExecMemoryPages[page];
	uint8_t state = meta->state;
	if (state == MEM_PAGE_TAIL) 
	{ 
		page = meta->head; 
		meta = &ExecMemoryPages[page]; 
		state = meta->state;
	}
	void *whole = NULL;
	if (state == MEM_PAGE_SLAB) 
	{
		/* Slab frees use only the size-class lock; an emptied slab hands
		 * its whole span back for scrubbing outside every lock. */
		int result = ExecSlabFree(r, page, p, bytes, kind, &whole);
		if (!whole) return result;
	}
	else
	{
		uint64_t lock = ExecMemoryEnter();
		if (meta->state == MEM_PAGE_HEAD &&
			(meta->kind == kind || (kind == MEM_KIND_MEM && meta->kind == MEM_KIND_ABS)) &&
			(kind == MEM_KIND_VEC || meta->requested == bytes) &&
			address == ExecMemoryBase + (uint64_t)page * EXEC_MEMORY_PAGE_SIZE &&
			MemAllocationCap(p, meta->bounded)) 
		{
			whole = ExecMemoryMapPhysical(r, page, meta->count, (size_t)meta->count * EXEC_MEMORY_PAGE_SIZE);
		}
		ExecMemoryLeave(lock);
		if (!whole) return 0;
	}
	{
		uint64_t lock = ExecMemoryEnter();
		size_t span = (size_t)meta->count * EXEC_MEMORY_PAGE_SIZE;
		meta->state = MEM_PAGE_RECLAIMING;
		ExecMemoryLeave(lock);
		ExecMemoryZero(whole, span);
		lock = ExecMemoryEnter();
		ExecMemoryReleaseClearedPages(page);
		ExecMemoryLeave(lock);
	}
	return 1;
}
