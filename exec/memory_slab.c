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

/* Descriptor free list. Protected by the Exec memory lock (page side).
 * Released descriptors use their existing next field. Never store allocator
 * links in delegated pages. */

static MemorySlab *free_slabs;
static uint32_t unused_slab;

/* Lock order: Exec memory lock, then the size-class lock. A class lock
 * protects one class list and the metadata of every slab in that class
 * (bitmaps, used, requested, capacity). A partial-slab allocation only ever
 * takes the class lock; capability derivation and zeroing for a claimed slot
 * run outside every lock because the occupied bit makes the slot private. */

static int Linked(const ExecMemList_t *r, const MemorySlab *s)
{
	return r->classes[s->class_index] == s || s->previous != NULL;
}

static void Link(ExecMemList_t *r, MemorySlab *s)
{
	s->previous = NULL;
	s->next = r->classes[s->class_index];
	if (s->next) s->next->previous = s;
	r->classes[s->class_index] = s;
}

static void Unlink(ExecMemList_t *r, MemorySlab *s)
{
	if (s->previous) s->previous->next = s->next;
	else r->classes[s->class_index] = s->next;
	if (s->next) s->next->previous = s->previous;
	s->previous = s->next = NULL;
}

/* Both locks held. Returns a descriptor linked at the class head. */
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
		.capacity    = span / ExecMemoryClasses[class_index]
	};
	Link(r, s);
	ExecMemoryPages[page].state     = MEM_PAGE_SLAB;
	ExecMemoryPages[page].requested = index;
	return s;
}

/* Size-class lock held. Reserves one aligned free slot in the bitmaps.
 * Returns the slot index, or -1 when the slab has no usable slot. */
static int ClaimSlot(MemorySlab *s, size_t bounded, size_t requested, uint8_t kind)
{
	size_t mask = MemAlignmentMask(bounded), block = ExecMemoryClasses[s->class_index];
	uint64_t data = ExecMemoryBase + (uint64_t)s->page * EXEC_MEMORY_PAGE_SIZE;
	for (uint32_t word = 0; word * 64 < s->capacity; ++word)
	{
		uint64_t candidates = ~s->occupied[word];
		while (candidates)
		{
			uint32_t i = word * 64 + __builtin_ctzll(candidates);
			if (i >= s->capacity) break;
			candidates &= candidates - 1;
			uint64_t address = data + (uint64_t)i * block;
			if (address & ~mask) continue;
			s->occupied[word] |= UINT64_C(1) << (i % 64);
			s->requested[i] = requested;
			if (kind == MEM_KIND_VEC) s->vectors[i / 64] |= UINT64_C(1) << (i % 64);
			s->used++;
			return (int)i;
		}
	}
	return -1;
}

/* Size-class lock held. Undo ClaimSlot after a failed derivation. */
static void ReleaseClaim(ExecMemList_t *r, MemorySlab *s, uint32_t slot)
{
	s->occupied[slot / 64] &= ~(UINT64_C(1) << (slot % 64));
	s->vectors[slot / 64]  &= ~(UINT64_C(1) << (slot % 64));
	s->requested[slot] = 0;
	s->used--;
	if (s->used < s->capacity && !Linked(r, s))
		Link(r, s);
}

/* Capability derivation and clearing run outside the class lock.
 * Returns NULL when the candidate cannot be derived. */
static void *FinishSlot(ExecMemList_t *r, uint32_t c, uint32_t page, uint32_t slot, size_t bounded)
{
	MemoryPage *meta = &ExecMemoryPages[page];
	void *root = ExecMemoryMapPhysical(r, page, meta->count, (size_t)meta->count * EXEC_MEMORY_PAGE_SIZE);
	if (!root) return NULL;
	uint64_t address = ExecMemoryBase + (uint64_t)page * EXEC_MEMORY_PAGE_SIZE
		+ (uint64_t)slot * ExecMemoryClasses[c];
	void *p = MemDerive(root, address, bounded);
	if (!p) return NULL;
	ExecMemoryZero(p, bounded);
	return p;
}

void *ExecSlabAllocate(ExecMemList_t *r, size_t requested, size_t bounded, uint8_t kind)
{
	uint32_t c = 0;
	while (c < MEM_CLASS_COUNT && ExecMemoryClasses[c] < bounded) c++;
	if (c == MEM_CLASS_COUNT) return NULL;

	/* Fast path: claim a slot in an existing partial slab under the class
	 * lock only, then derive and clear it outside every lock. */
	for (;;)
	{
		uint64_t state = ExecMemoryClassEnter(r, c);
		MemorySlab *s = r->classes[c];
		int slot = -1;
		while (s && (slot = ClaimSlot(s, bounded, requested, kind)) < 0)
			s = s->next;
		if (slot < 0)
		{
			ExecMemoryClassLeave(r, c, state);
			break;
		}
		uint32_t page = s->page;
		int full = s->used == s->capacity;
		if (full) Unlink(r, s);
		ExecMemoryClassLeave(r, c, state);
		void *p = FinishSlot(r, c, page, (uint32_t)slot, bounded);
		if (p) return p;
		state = ExecMemoryClassEnter(r, c);
		if (full) Link(r, s);
		ReleaseClaim(r, s, (uint32_t)slot);
		ExecMemoryClassLeave(r, c, state);
	}

	/* No partial slab has a free slot: grow one. Page metadata and the
	 * class list are both needed, in the defined lock order. */
	uint64_t state = ExecMemoryEnter();
	uint64_t classState = ExecMemoryClassEnter(r, c);
	MemorySlab *s = NewSlab(r, c);
	if (!s)
	{
		ExecMemoryClassLeave(r, c, classState);
		ExecMemoryLeave(state);
		return NULL;
	}
	uint32_t page = s->page;
	int slot = ClaimSlot(s, bounded, requested, kind);
	if (slot < 0)
	{
		/* Descriptor allocated but no slot fit: release it. */
		Unlink(r, s);
		ExecMemoryZero(s, sizeof(*s));
		s->next = free_slabs;
		free_slabs = s;
		ExecMemoryReleasePages(page);
		ExecMemoryClassLeave(r, c, classState);
		ExecMemoryLeave(state);
		return NULL;
	}
	int full = s->used == s->capacity;
	if (full) Unlink(r, s);
	ExecMemoryClassLeave(r, c, classState);
	ExecMemoryLeave(state);
	void *p = FinishSlot(r, c, page, (uint32_t)slot, bounded);
	if (p) return p;
	state = ExecMemoryEnter();
	classState = ExecMemoryClassEnter(r, c);
	if (full) Link(r, s);
	ReleaseClaim(r, s, (uint32_t)slot);
	ExecMemoryClassLeave(r, c, classState);
	ExecMemoryLeave(state);
	return NULL;
}

/* Size-class lock held. Validates, maps, derives and clears the slot.
 * Sets *empty when this was the last allocated slot: the slab is then
 * unlinked and marked unallocated for the caller to scrub and release.
 * An unsuccessful free leaves all metadata and the slot unchanged. */
static int FreeSlot(ExecMemList_t *r, MemorySlab *s, uint32_t page, void *p, size_t bytes, uint8_t kind, int *empty)
{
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

	MemoryPage *meta = &ExecMemoryPages[page];
	void *root = ExecMemoryMapPhysical(r, page, meta->count, (size_t)meta->count * EXEC_MEMORY_PAGE_SIZE);
	if (!root) return 0;

	if (s->used == 1)
	{
		/* The last slot owns the entire remaining slab. The caller maps,
		 * clears and releases the span outside the class lock. */
		Unlink(r, s);
		s->allocated = 0;
		*empty = 1;
		return 1;
	}

	void *whole = MemDerive(root, address, block);
	if (!whole) return 0;

	ExecMemoryZero(whole, block);
	if (s->used == s->capacity)
		Link(r, s);
	--s->used;
	s->requested[slot]     = 0;
	s->occupied[slot / 64] &= ~(UINT64_C(1) << (slot % 64));
	s->vectors[slot / 64]  &= ~(UINT64_C(1) << (slot % 64));
	return 1;
}

int ExecSlabFree(ExecMemList_t *r, uint32_t page, void *p, size_t bytes, uint8_t kind, void **reclaim)
{
	MemoryPage *meta = &ExecMemoryPages[page];
	if (meta->requested >= MAX_SLABS) return 0;

	MemorySlab *s = &slabs[meta->requested];
	if (!s->allocated || s->page != page) return 0;

	uint32_t c = s->class_index;
	uint64_t state = ExecMemoryClassEnter(r, c);
	int empty = 0;
	int freed = FreeSlot(r, s, page, p, bytes, kind, &empty);
	ExecMemoryClassLeave(r, c, state);
	if (!freed) return 0;
	if (!empty) return 1;

	/* Scrub and release the whole slab outside the class lock. */
	*reclaim = ExecMemoryMapPhysical(r, page, meta->count,
		(size_t)meta->count * EXEC_MEMORY_PAGE_SIZE);
	if (!*reclaim)
	{
		/* Map failed: put the descriptor back so the slot is not lost. */
		state = ExecMemoryClassEnter(r, c);
		s->allocated = 1;
		Link(r, s);
		ExecMemoryClassLeave(r, c, state);
		return 0;
	}
	/* Recycle the descriptor under the page lock after the class lock is gone.
	 * The slab is already unlinked and marked unallocated. */
	uint64_t lock = ExecMemoryEnter();
	ExecMemoryZero(s, sizeof(*s));
	s->next = free_slabs;
	free_slabs = s;
	ExecMemoryLeave(lock);
	return 1;
}

size_t ExecSlabAvailable(const ExecMemList_t *r, int largest)
{
	ExecMemList_t *list = (ExecMemList_t *)r;
	size_t available = 0;
	for (uint32_t c = 0; c < MEM_CLASS_COUNT; c++)
	{
		uint64_t state = ExecMemoryClassEnter(list, c);
		for (const MemorySlab *s = list->classes[c]; s; s = s->next)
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
		ExecMemoryClassLeave(list, c, state);
	}
	return available;
}