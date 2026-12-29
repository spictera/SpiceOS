/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */

#include "memory_internal.h"

MemoryPage ExecMemoryPages[EXEC_MEMORY_MAX_PAGES];
ExecMemList_t ExecMemoryRegions[EXEC_MEMORY_MAX_REGIONS];
ExecMemList_t *ExecMemoryLists;
/* One-based region index. Region descriptors are permanent. Publish
 * the common single-region case without exposing mutable list links. */
uint32_t ExecMemorySingleRegion;
void ExecMemoryPublishRegions(void)
{
	uint32_t index = ExecMemoryLists && !ExecMemoryLists->next
		? (uint32_t)(ExecMemoryLists - ExecMemoryRegions) + 1 : 0;
	__atomic_store_n(&ExecMemorySingleRegion, index, __ATOMIC_RELEASE);
}
void *ExecMemoryRoot;
uint64_t ExecMemoryBase;
size_t ExecMemoryBytes;
static uint32_t page_hint[EXEC_MEMORY_MAX_REGIONS];
typedef uint64_t MemoryWord __attribute__((may_alias));

void ExecMemoryZero(void *p, size_t bytes)
{
	/* Zeroing intentionally clears any capability tags left in recycled RAM. */
	volatile unsigned char *target = p;
	while (bytes && ((uintptr_t)target & (sizeof(MemoryWord)-1))) 
	{
		*target++ = 0; bytes--;
	}
	/* Keep volatile stores for capability tag clearing, with one loop
	 * branch per cache line on page-sized runs. */
	while (bytes >= 8 * sizeof(MemoryWord))
	{
		volatile MemoryWord *words = (volatile MemoryWord *)target;
		for (unsigned i = 0; i < 8; ++i) words[i] = 0;
		target += 8 * sizeof(MemoryWord);
		bytes -= 8 * sizeof(MemoryWord);
	}
	while (bytes >= sizeof(MemoryWord)) 
	{
		*(volatile MemoryWord *)target = 0;
		target += sizeof(MemoryWord); bytes -= sizeof(MemoryWord);
	}
	while (bytes--) *target++ = 0;
}
int ExecMemoryMatches(const ExecMemList_t *list, uint32_t flags)
{ 
	return (list->attributes & (flags & MEM_SELECTOR)) == (flags & MEM_SELECTOR); 
}
ExecMemList_t *ExecMemoryFindRegion(uint64_t address)
{
	for (ExecMemList_t *r = ExecMemoryLists; r; r = r->next)
		if (address >= r->base && address - r->base < r->bytes) return r;
	return NULL;
}
ExecMemList_t *ExecMemoryResolveList(ExecMemList_t *handle)
{
	if (!MemTagged(handle)) return NULL;
#if defined(__CHERI_PURE_CAPABILITY__)
	if (__builtin_cheri_base_get(handle) != MemAddress(handle) ||
		__builtin_cheri_length_get(handle) != sizeof(ExecMemList_t) ||
		__builtin_cheri_perms_get(handle) != __CHERI_CAP_PERMISSION_GLOBAL__) 
		return NULL;
#endif
	for (uint32_t i = 0; i < EXEC_MEMORY_MAX_REGIONS; i++)
		if (MemAddress(handle) == MemAddress(&ExecMemoryRegions[i]) && ExecMemoryRegions[i].defined)
			return &ExecMemoryRegions[i];
	return NULL;
}
void *ExecMemoryMapPhysical(ExecMemList_t *r, uint32_t page,
	uint32_t pages, size_t bounded)
{
	if (!r || !pages || page < r->first_page || page - r->first_page >= r->pages ||
		pages > r->pages - (page - r->first_page) || !bounded ||
		bounded > (size_t)pages * EXEC_MEMORY_PAGE_SIZE) 
		return NULL;
	uint64_t address = ExecMemoryBase + (uint64_t)page * EXEC_MEMORY_PAGE_SIZE;
	return MemDerive(r->root, address, bounded);
}
uint32_t ExecMemoryClaimPages(ExecMemList_t *r, uint32_t pages,
	size_t mask, uint32_t absolute)
{
	if (!pages || pages > r->pages) return MEM_INVALID_PAGE;
	uint32_t first = r->first_page, end = first + r->pages;
	if (absolute != MEM_INVALID_PAGE) 
	{
		if (absolute < first || absolute >= end || pages > end - absolute) return MEM_INVALID_PAGE;
		first = absolute;
	}
	uint32_t region=(uint32_t)(r-ExecMemoryRegions);
	uint32_t hint=page_hint[region];
	if(hint<first||hint>=end)hint=first;

	/* Try unused space after the last allocation first. If that fails, scan
	 * the whole region so runs crossing the hint are still found. */

	for(unsigned pass=0;pass<2;pass++)
	{
		uint32_t count = 0, start = first;
		uint32_t begin=absolute!=MEM_INVALID_PAGE||pass?first:hint;
		for (uint32_t p = begin; p < end; p++) 
		{
			if (ExecMemoryPages[p].state != MEM_PAGE_FREE) 
			{
				count = 0;
				if (absolute != MEM_INVALID_PAGE) return MEM_INVALID_PAGE;
				continue;
			}
			if (!count) 
			{
				uint64_t address = ExecMemoryBase + (uint64_t)p * EXEC_MEMORY_PAGE_SIZE;
				if (address & ~mask) 
				{
					if (absolute != MEM_INVALID_PAGE) return MEM_INVALID_PAGE;
					continue;
				}
				start = p;
			}
			if (++count != pages) continue;
			for (uint32_t i = 0; i < pages; i++) 
			{
				ExecMemoryResetPage(&ExecMemoryPages[start + i], i ? MEM_PAGE_TAIL : MEM_PAGE_HEAD, start, i ? 0 : pages);
			}
			if(absolute==MEM_INVALID_PAGE)page_hint[region]=start+pages;
			return start;
		}
		if(absolute!=MEM_INVALID_PAGE||hint==first)break;
	}
	return MEM_INVALID_PAGE;
}
void ExecMemoryReleasePages(uint32_t page)
{
	MemoryPage *head = &ExecMemoryPages[page];
	uint32_t count = head->count;
	ExecMemList_t *r = ExecMemoryFindRegion(ExecMemoryBase + (uint64_t)page * EXEC_MEMORY_PAGE_SIZE);
	void *mapped = ExecMemoryMapPhysical(r, page, count, (size_t)count * EXEC_MEMORY_PAGE_SIZE);
	if (mapped) ExecMemoryZero(mapped, (size_t)count * EXEC_MEMORY_PAGE_SIZE);
	ExecMemoryReleaseClearedPages(page);
}
void ExecMemoryReleaseClearedPages(uint32_t page)
{
	uint32_t count=ExecMemoryPages[page].count;
	for (uint32_t i = 0; i < count; i++) ExecMemoryResetPage(&ExecMemoryPages[page + i], MEM_PAGE_FREE, 0, 0);
}
size_t ExecMemoryFreePages(const ExecMemList_t *r)
{
	size_t count = 0;
	for (uint32_t p = r->first_page; p < r->first_page + r->pages; p++)
		if (ExecMemoryPages[p].state == MEM_PAGE_FREE) count++;
	return count * EXEC_MEMORY_PAGE_SIZE;
}
static size_t LargestInRun(uint32_t start, uint32_t count)
{
	uint64_t base = ExecMemoryBase + (uint64_t)start * EXEC_MEMORY_PAGE_SIZE;
	size_t total = (size_t)count * EXEC_MEMORY_PAGE_SIZE;
	for (size_t candidate = total; candidate; candidate -= EXEC_MEMORY_PAGE_SIZE) 
	{
		size_t represented = MemRepresentable(candidate), mask = MemAlignmentMask(candidate);
		if (represented < candidate || represented > total) continue;
		uint64_t aligned = (base + ~mask) & mask;
		if (aligned >= base && aligned - base <= total && represented <= total - (aligned - base))
			return candidate;
	}
	return 0;
}
size_t ExecMemoryLargestPages(const ExecMemList_t *r)
{
	size_t largest = 0;
	uint32_t run = 0, start = r->first_page;
	uint32_t end = r->first_page + r->pages;
	for (uint32_t p = r->first_page; p <= end; p++) 
	{
		if (p < end && ExecMemoryPages[p].state == MEM_PAGE_FREE) 
		{
			if (!run) start = p;
			run++;
		} 
		else if (run) 
		{
			size_t bytes = LargestInRun(start, run);
			if (bytes > largest) largest = bytes;
			run = 0;
		}
	}
	return largest;
}
int ExecMemoryInit(void *root, size_t bytes)
{
	if (!bytes || bytes % EXEC_MEMORY_PAGE_SIZE ||
		bytes / EXEC_MEMORY_PAGE_SIZE > EXEC_MEMORY_MAX_PAGES ||
		MemAddress(root) % EXEC_MEMORY_PAGE_SIZE ||
		!MemCovers(root, bytes, EXEC_MEM_DATA_PERMS) ||
		MemAddress(root) > UINT64_MAX - bytes) 
		return 0;
	root = MemDerive(root, MemAddress(root), bytes);
	if (!root) return 0;
	uint64_t state = ExecMemoryEnter();
	if (ExecMemoryRoot) { ExecMemoryLeave(state); return 0; }
	ExecMemoryRoot = root;
	ExecMemoryBase = MemAddress(root);
	ExecMemoryBytes = bytes;
	ExecMemoryLeave(state);
	ExecMemList_t *list = ExecCreateMemList(root, bytes, MEMF_PUBLIC | MEMF_FAST, 0, "System RAM");
	return list && ExecAddMemList(list);
}
ExecMemList_t *ExecMemoryPrimaryList(void)
{ 
	return MemOpaque(&ExecMemoryRegions[0], sizeof(ExecMemList_t)); 
}
