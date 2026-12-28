/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */

#include "memory_internal.h"

const uint16_t ExecMemoryClasses[MEM_CLASS_COUNT] = {
	16,32,48,64,80,96,112,128,160,192,224,256,
	320,384,448,512,640,768,896,1024,1280,1536,1792,2048
};

/* Permanently outside allocatable RAM. A freed data page may change size class,
 * but an old capability to that page can NEVER become a metadata capability. */

#define MAX_SLABS 4096u
#define MAX_SLOTS 256u

struct MemorySlab {
	MemorySlab *next, *previous;
	uint32_t page;
	uint16_t class_index, capacity, used, allocated;
	uint64_t occupied[MAX_SLOTS / 64];
	uint64_t vectors[MAX_SLOTS / 64];
	uint16_t requested[MAX_SLOTS]; /* Zero means a free slot. */
};

static MemorySlab slabs[MAX_SLABS];

/* Protected by the Exec memory lock. Released descriptors use their
 * existing next field. Never store allocator links in delegated pages. */

static MemorySlab *free_slabs;
static uint32_t unused_slab;
static void Unlink(ExecMemList_t *r, MemorySlab *s)
{
	if (s->previous) s->previous->next = s->next;
	else r->classes[s->class_index] = s->next;
	if (s->next) s->next->previous = s->previous;
}
static void DetachSlab(ExecMemList_t *r, MemorySlab *s)
{
	Unlink(r, s);
	ExecMemoryZero(s, sizeof(*s));
	s->next = free_slabs;
	free_slabs = s;
}

static MemorySlab *NewSlab(ExecMemList_t *r, uint32_t class_index)
{
	if (!free_slabs && unused_slab == MAX_SLABS) return NULL;

	uint32_t pages = ExecMemoryClasses[class_index] >= 512 ? 4 : 1;
	uint32_t page = ExecMemoryClaimPages(r, pages, SIZE_MAX, MEM_INVALID_PAGE);

	if (page == MEM_INVALID_PAGE) return NULL;

	size_t span = (size_t)pages * EXEC_MEMORY_PAGE_SIZE;
	void *data = ExecMemoryMapPhysical(r, page, pages, span);

	if (!data)
	{
		ExecMemoryReleasePages(page);
		return NULL;
	}

	/* Each slot is cleared immediately before delegation below. Clearing the
	 * whole span here as well duplicates that work for short-lived slabs. */

	/* Consume a descriptor only after both page operations succeeded. */
	MemorySlab *s = free_slabs;

	if (s) free_slabs = s->next;
	else s = &slabs[unused_slab++];

	uint32_t index = (uint32_t)(s - slabs);
	*s = (MemorySlab) {
		.page        = page,
		.class_index = class_index,
		.allocated   = 1,
		.capacity    = span / ExecMemoryClasses[class_index],
		.next        = r->classes[class_index]
	};
	if (s->next) s->next->previous = s;
	r->classes[class_index] = s;
	ExecMemoryPages[page].state     = MEM_PAGE_SLAB;
	ExecMemoryPages[page].requested = index;
	return s;
}
void *ExecSlabAllocate(ExecMemList_t *r, size_t requested, size_t bounded, uint8_t kind)
{
	uint32_t c = 0;
	while (c < MEM_CLASS_COUNT && ExecMemoryClasses[c] < bounded) c++;

	if (c == MEM_CLASS_COUNT) return NULL;

	MemorySlab *s = r->classes[c];

	if (!s) s = NewSlab(r, c);
	if (!s) return NULL;

	size_t mask = MemAlignmentMask(bounded), block = ExecMemoryClasses[c];
	MemoryPage *meta = &ExecMemoryPages[s->page];
	void *root = ExecMemoryMapPhysical(r, s->page, meta->count, (size_t)meta->count * EXEC_MEMORY_PAGE_SIZE);

	/* Search at most four words in the first partial slab. Keep candidates
	 * local until capability derivation succeeds. The last word can have
	 * unused high bits, even for slab sizes smaller than 64 slots. */

	for (uint32_t word = 0; root && word * 64 < s->capacity; ++word)
	{
		uint64_t candidates = ~s->occupied[word];
		while (candidates)
		{
			uint32_t i = word * 64 + __builtin_ctzll(candidates);

			if (i >= s->capacity) break;

			candidates &= candidates - 1;
			uint64_t address = MemAddress(root) + i * block;

			if (address & ~mask) continue;

			void *p = MemDerive(root, address, bounded);

			if (!p) continue;

			ExecMemoryZero(p, bounded);
			s->occupied[word] |= UINT64_C(1) << (i % 64);
			s->requested[i] = requested;

			if (kind == MEM_KIND_VEC) s->vectors[i / 64] |= UINT64_C(1) << (i % 64);

			s->used++;

			/* Only partial slabs belong to the allocation search list. Full
			 * slabs remain reachable through their protected page metadata. */

			if (s->used == s->capacity)
			{
				Unlink(r, s);
				s->next = s->previous = NULL;
			}
			return p;
		}
	}
	if (!s->used)
	{
		uint32_t page = s->page;
		DetachSlab(r, s);
		ExecMemoryReleasePages(page);
	}
	return NULL;
}
int ExecSlabFree(ExecMemList_t *r, uint32_t page, void *p, size_t bytes, uint8_t kind, void **reclaim)
{
	MemoryPage *meta = &ExecMemoryPages[page];

	if (meta->requested >= MAX_SLABS) return 0;

	MemorySlab *s = &slabs[meta->requested];

	if (!s->allocated || s->page != page) return 0;

	uint64_t data = ExecMemoryBase + (uint64_t)page * EXEC_MEMORY_PAGE_SIZE, address = MemAddress(p);
	size_t block = ExecMemoryClasses[s->class_index];

	if (address < data || (address - data) % block) return 0;

	size_t slot = (address - data) / block;

	if (slot >= s->capacity) return 0;

	size_t requested = s->requested[slot];
	uint8_t actual_kind = (s->vectors[slot / 64] & (UINT64_C(1) << (slot % 64))) ? MEM_KIND_VEC : MEM_KIND_MEM;

	if (!requested || kind != actual_kind || (kind == MEM_KIND_MEM && requested != bytes) ||
		!MemAllocationCap(p, MemRepresentable(requested))) 
		return 0;

	/* The last slot owns the entire remaining slab. Detach the descriptor
	 * under the lock and let the caller scrub the full run outside it.
	 * Map first so an unsuccessful free leaves all metadata intact. */
	if (s->used == 1)
	{
		*reclaim = ExecMemoryMapPhysical(r, page, meta->count,
			(size_t)meta->count * EXEC_MEMORY_PAGE_SIZE);
		if (!*reclaim) return 0;
		DetachSlab(r, s);
		return 1;
	}

	void *root = ExecMemoryMapPhysical(r, page, meta->count, (size_t)meta->count * EXEC_MEMORY_PAGE_SIZE);
	void *whole = root ? MemDerive(root, address, block) : NULL;

	if (!whole) return 0;

	ExecMemoryZero(whole, block);
	s->requested[slot]      = 0;
	s->occupied[slot / 64] &= ~(UINT64_C(1) << (slot % 64));
	s->vectors[slot / 64]  &= ~(UINT64_C(1) << (slot % 64));

	if (s->used == s->capacity) 
	{
		s->previous = NULL; s->next = r->classes[s->class_index];

		if (s->next) s->next->previous = s;

		r->classes[s->class_index] = s;
	}
	--s->used;
	return 1;
}
size_t ExecSlabAvailable(const ExecMemList_t *r, int largest)
{
	size_t available = 0;
	for (uint32_t c = 0; c < MEM_CLASS_COUNT; c++) 
	{
		for (const MemorySlab *s = r->classes[c]; s; s = s->next) 
		{
			size_t free_slots = s->capacity - s->used;
			if (largest) 
			{
				if (free_slots && ExecMemoryClasses[c] > available) 
					available = ExecMemoryClasses[c];
			} 
			else 
				available += free_slots * ExecMemoryClasses[c];
		}
	}
	return available;
}
