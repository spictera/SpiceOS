/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */

#ifndef EXEC_MEMORY_INTERNAL_H
#define EXEC_MEMORY_INTERNAL_H

#include "memory.h"
#include "memory_capability.h"

#define MEM_SELECTOR (MEMF_PUBLIC | MEMF_FAST)
#define MEM_ALLOC_FLAGS (MEM_SELECTOR | MEMF_CLEAR)
#define MEM_CLASS_COUNT 24u
#define MEM_INVALID_PAGE UINT32_MAX
#define MEM_PAGE_OFFLINE 0u
#define MEM_PAGE_FREE 1u
#define MEM_PAGE_HEAD 2u
#define MEM_PAGE_TAIL 3u
#define MEM_PAGE_SLAB 4u
#define MEM_PAGE_INITIALIZING 5u
#define MEM_PAGE_RECLAIMING 6u
#define MEM_KIND_MEM 1u
#define MEM_KIND_VEC 2u
#define MEM_KIND_ABS 3u

typedef struct MemoryPage {
	size_t requested, bounded;
	uint32_t head, count;
	uint8_t state, kind;
	/* Published only for live slabs. Access atomically, including while
	 * pages change ownership. Fits in the existing alignment padding. */
	uint32_t slab_route;
} MemoryPage;

typedef struct MemorySlab MemorySlab;
struct ExecMemList {
	void *root;
	struct ExecMemList *next;
	MemorySlab *classes[MEM_CLASS_COUNT];
	volatile uint32_t class_locks[MEM_CLASS_COUNT];
	uint64_t base;
	size_t bytes;
	uint32_t first_page, pages;
	uint32_t attributes;
	int8_t priority;
	uint8_t defined, attached;
	char name[32];
};

extern MemoryPage ExecMemoryPages[EXEC_MEMORY_MAX_PAGES];
extern ExecMemList_t ExecMemoryRegions[EXEC_MEMORY_MAX_REGIONS];
extern ExecMemList_t *ExecMemoryLists;
extern void *ExecMemoryRoot;
extern uint64_t ExecMemoryBase;
extern size_t ExecMemoryBytes;
extern const uint16_t ExecMemoryClasses[MEM_CLASS_COUNT];

/* Never overwrite slab_route with a non-atomic aggregate assignment.
 * The old owner clears it before handing pages back to the page pool. */
static inline void ExecMemoryResetPage(MemoryPage *page, uint8_t state, uint32_t head, uint32_t count)
{
	page->requested = page->bounded = 0;
	page->head = head;
	page->count = count;
	page->state = state;
	page->kind = 0;
}

extern uint32_t ExecMemorySingleRegion;
void ExecMemoryPublishRegions(void);
uint64_t ExecMemoryEnter(void);
void ExecMemoryLeave(uint64_t state);
/* Per size-class slab lock: serialises one class list and its slabs only. */
uint64_t ExecMemoryClassEnter(ExecMemList_t *list, uint32_t class_index);
void ExecMemoryClassLeave(ExecMemList_t *list, uint32_t class_index, uint64_t state);
int InitExecMemory(void);
int ExecMemoryInit(void *root, size_t bytes);
ExecMemList_t *ExecMemoryPrimaryList(void);
void ExecMemoryZero(void *p, size_t bytes);
ExecMemList_t *ExecMemoryFindRegion(uint64_t address);
ExecMemList_t *ExecMemoryResolveList(ExecMemList_t *handle);
int ExecMemoryMatches(const ExecMemList_t *list, uint32_t flags);
/* Identity physical mapper: derives only from the owning region capability;
 * it never mints authority from a caller-provided integer physical address. */
void *ExecMemoryMapPhysical(ExecMemList_t *list, uint32_t page, uint32_t pages, size_t bounded_bytes);
uint32_t ExecMemoryClaimPages(ExecMemList_t *list, uint32_t pages, size_t alignment_mask, uint32_t absolute_page);
void ExecMemoryReleasePages(uint32_t page);
void ExecMemoryReleaseClearedPages(uint32_t page);
size_t ExecMemoryFreePages(const ExecMemList_t *list);
size_t ExecMemoryLargestPages(const ExecMemList_t *list);
void *ExecMemoryAllocate(size_t bytes, uint32_t flags, uint8_t kind);
int ExecMemoryFree(void *p, size_t bytes, uint8_t kind);
void *ExecSlabAllocate(ExecMemList_t *list, size_t requested, size_t bounded, uint8_t kind);
int ExecSlabFree(uint32_t page, uint32_t route, void *p, size_t bytes, uint8_t kind, void **reclaim, size_t *span);
size_t ExecSlabAvailable(const ExecMemList_t *list, int largest);
#endif
