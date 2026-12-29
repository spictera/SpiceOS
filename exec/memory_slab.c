/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */

#include "memory_internal.h"
#include "smp_config.h"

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
	uint16_t class_index, capacity, region;
	uint64_t occupied[MAX_SLOTS / 64];
	/* These atomics live for the lifetime of the kernel, even when the
	 * descriptor changes owners. Never memset or aggregate-assign them. */
	uint32_t reservations;
	uint32_t claims[MAX_SLOTS];
};

static MemorySlab slabs[MAX_SLABS];

#ifdef EXEC_MEMORY_HOST_TEST
static _Thread_local uint32_t hints[MEM_CLASS_COUNT];
#define LocalHints() hints
#else
extern uint32_t ExecCurrentHart(void);
static struct { _Alignas(64) uint32_t index[MEM_CLASS_COUNT]; } hints[MAX_HARTS];
#define LocalHints() hints[ExecCurrentHart()].index
#endif

/* Reservations include slots being claimed or scrubbed. The class lock
 * serializes transitions to/from full or empty and list edits only.
 * A successful increment pins all immutable descriptor fields. */
#define COUNT_MASK 511u
#define ROUTE_SHIFT 12u
#define CLAIM_SHIFT 13u
#define VECTOR_BIT 4096u
_Static_assert(MAX_SLABS == (1u << ROUTE_SHIFT), "descriptor field");
_Static_assert(EXEC_MEMORY_MAX_PAGES <= (1u << (32-CLAIM_SHIFT)), "page field");

static uint32_t Owner(ExecMemList_t *r, unsigned c)
{
	return (1 + (uint32_t)(r - ExecMemoryRegions) * MEM_CLASS_COUNT + c) << 9;
}

static unsigned Capacity(unsigned c)
{
	unsigned block = ExecMemoryClasses[c];
	return (block >= 512 ? 4 : 1) * EXEC_MEMORY_PAGE_SIZE / block;
}

/* Descriptor free list. Protected by the Exec memory lock (page side).
 * Released descriptors use their existing next field. Never store allocator
 * links in delegated pages. */

static MemorySlab *free_slabs;
static uint32_t unused_slab;

/* Lock order for growth is page then class. */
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
	if (!r->attached || (!free_slabs && unused_slab == MAX_SLABS)) return NULL;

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
	s->page = page;
	s->class_index = class_index;
	s->capacity = Capacity(class_index);
	s->region = (uint16_t)(r - ExecMemoryRegions);
	Link(r, s);
	ExecMemoryPages[page].state     = MEM_PAGE_SLAB;
	ExecMemoryPages[page].requested = index;
	return s;
}

static void RecycleDescriptor(MemorySlab *s)
{
	/* Final release has already cleared every bitmap bit and claim. */
	s->next = free_slabs;
	free_slabs = s;
}

/* A hint is an index, never a borrowed pointer. Even if preempted or
 * migrated, a stale index can only reserve a matching live slab. */
static int Reserve(ExecMemList_t *r, MemorySlab *s, uint32_t owner, unsigned capacity, int locked)
{
	uint32_t old = __atomic_load_n(&s->reservations, __ATOMIC_RELAXED);
	while ((old & ~COUNT_MASK) == owner && (old & COUNT_MASK) < capacity - !locked)
	{
		if (__atomic_compare_exchange_n(&s->reservations, &old, old + 1, 0,
			__ATOMIC_ACQ_REL, __ATOMIC_RELAXED))
		{
			if ((old & COUNT_MASK) + 1 == capacity)
				Unlink(r, s);
			return 1;
		}
	}
	return 0;
}

/* Return one reservation after its bit has been released. Only the
 * last reservation can unpublish pages. A competing fast reservation
 * changes the CAS value and forces a retry before any list mutation. */
static void Release(ExecMemList_t *r, MemorySlab *s, void **reclaim, size_t *span)
{
	unsigned c = s->class_index, capacity = s->capacity;
	uint32_t old = __atomic_load_n(&s->reservations, __ATOMIC_RELAXED);
	uint64_t state = 0;
	int locked = 0;
	for (;;)
	{
		unsigned count = old & COUNT_MASK;
		if (!locked && (count == 1 || count == capacity))
		{
			state = ExecMemoryClassEnter(r, c);
			locked = 1;
			continue;
		}
		if (!__atomic_compare_exchange_n(&s->reservations, &old, count == 1 ? 0 : old - 1,
			0, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED))
			continue;
		if (count == capacity) Link(r, s);
		if (count != 1)
		{
			if (locked) ExecMemoryClassLeave(r, c, state);
			return;
		}
		break;
	}
	Unlink(r, s);
	uint32_t page = s->page;
	MemoryPage *meta = &ExecMemoryPages[page];
	*span = (size_t)meta->count * EXEC_MEMORY_PAGE_SIZE;
	*reclaim = ExecMemoryMapPhysical(r, page, meta->count, *span);
	for (uint32_t i = 0; i < meta->count; ++i)
		__atomic_store_n(&ExecMemoryPages[page+i].slab_route, 0, __ATOMIC_RELEASE);
	ExecMemoryClassLeave(r, c, state);
	uint64_t lock = ExecMemoryEnter();
	meta->state = MEM_PAGE_RECLAIMING;
	RecycleDescriptor(s);
	ExecMemoryLeave(lock);
}

void *ExecSlabAllocate(ExecMemList_t *r, size_t requested, size_t bounded, uint8_t kind)
{
	unsigned c = 0;
	while (c < MEM_CLASS_COUNT && ExecMemoryClasses[c] < bounded) ++c;
	if (c == MEM_CLASS_COUNT) return NULL;
	unsigned block = ExecMemoryClasses[c], capacity = Capacity(c);
	if (block & ~MemAlignmentMask(bounded)) return NULL;
	uint32_t owner = Owner(r, c);
	uint32_t *hint = &LocalHints()[c];
	MemorySlab *s = &slabs[__atomic_load_n(hint, __ATOMIC_RELAXED)];
	if (!Reserve(r, s, owner, capacity, 0))
	{
		s = NULL;
		for (unsigned grow = 0; grow <= 1 && !s; ++grow)
		{
			uint64_t lock = grow ? ExecMemoryEnter() : 0;
			uint64_t state = ExecMemoryClassEnter(r, c);
			s = r->classes[c];
			if (s && !Reserve(r, s, owner, capacity, 1)) s = NULL;
			if (!s && grow && (s = NewSlab(r, c)))
			{
				uint32_t route = (((owner >> 9) << ROUTE_SHIFT) | (uint32_t)(s - slabs)) << 2;
				for (unsigned i = 0; i < ExecMemoryPages[s->page].count; ++i)
					__atomic_store_n(&ExecMemoryPages[s->page+i].slab_route, route | i, __ATOMIC_RELEASE);
				__atomic_store_n(&s->reservations, owner | 1, __ATOMIC_RELEASE);
			}
			ExecMemoryClassLeave(r, c, state);
			if (grow) ExecMemoryLeave(lock);
		}
		if (!s) return NULL;
		__atomic_store_n(hint, (uint32_t)(s - slabs), __ATOMIC_RELAXED);
	}

	/* A reservation guarantees a free bit, though concurrent claims can
	 * move that bit between words while we scan. */
	for (;;)
	{
		for (unsigned w = 0; w * 64 < capacity; ++w)
		{
			uint64_t old = __atomic_load_n(&s->occupied[w], __ATOMIC_RELAXED);
			while (~old)
			{
				unsigned slot = w * 64 + __builtin_ctzll(~old);
				if (slot >= capacity) break;
				uint64_t bit = UINT64_C(1) << (slot % 64);
				if (!__atomic_compare_exchange_n(&s->occupied[w], &old, old | bit, 0,
					__ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) continue;
				uint64_t address = ExecMemoryBase + (uint64_t)s->page * EXEC_MEMORY_PAGE_SIZE + slot * block;
				void *p = MemDerive(r->root, address, bounded);
				if (!p)
				{
					__atomic_fetch_and(&s->occupied[w], ~bit, __ATOMIC_RELEASE);
					void *mapping = NULL;
					size_t span;
					uint32_t page = s->page;
					Release(r, s, &mapping, &span);
					if (mapping)
					{
						ExecMemoryZero(mapping, span);
						uint64_t lock = ExecMemoryEnter();
						ExecMemoryReleaseClearedPages(page);
						ExecMemoryLeave(lock);
					}
					return NULL;
				}
				ExecMemoryZero(p, bounded);
				uint32_t claim = (s->page << CLAIM_SHIFT) | (kind == MEM_KIND_VEC ? VECTOR_BIT : 0) | requested;
				__atomic_store_n(&s->claims[slot], claim, __ATOMIC_RELEASE);
				return p;
			}
		}
	}
}

int ExecSlabFree(uint32_t page, uint32_t route, void *p, size_t bytes, uint8_t kind,
	void **reclaim, size_t *span)
{
	page -= route & 3u;
	unsigned index = (route >> (2 + ROUTE_SHIFT)) - 1;
	unsigned c = index % MEM_CLASS_COUNT;
	MemorySlab *s = &slabs[(route >> 2) & (MAX_SLABS - 1)];
	unsigned block = ExecMemoryClasses[c];
	uint64_t address = MemAddress(p);
	size_t offset = address - (ExecMemoryBase + (uint64_t)page * EXEC_MEMORY_PAGE_SIZE);
	unsigned slot = offset / block;
	if (offset % block || slot >= Capacity(c)) return 0;

	/* Only the winner owns the reservation. Before that CAS, even a
	 * duplicate free racing descriptor reuse reads only permanent atoms. */
	uint32_t claim = __atomic_load_n(&s->claims[slot], __ATOMIC_ACQUIRE);
	unsigned requested = claim & (VECTOR_BIT - 1);
	size_t bounded = MemRepresentable(requested);
	if (!requested || (claim >> CLAIM_SHIFT) != page || bounded > block ||
		(c && bounded <= ExecMemoryClasses[c-1]) ||
		!!(claim & VECTOR_BIT) != (kind == MEM_KIND_VEC) ||
		(kind == MEM_KIND_MEM && requested != bytes) || !MemAllocationCap(p, bounded))
		return 0;
	ExecMemList_t *r = &ExecMemoryRegions[index / MEM_CLASS_COUNT];
	void *whole = MemDerive(r->root, address, block);
	if (!whole || !__atomic_compare_exchange_n(&s->claims[slot], &claim, 0, 0,
		__ATOMIC_ACQ_REL, __ATOMIC_RELAXED)) return 0;
	ExecMemoryZero(whole, block);
	__atomic_fetch_and(&s->occupied[slot / 64], ~(UINT64_C(1) << (slot % 64)), __ATOMIC_RELEASE);
	/* A stale route may name a prior region over the same physical
	 * pages. The winning claim pins the actual owner until release. */
	Release(&ExecMemoryRegions[s->region], s, reclaim, span);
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
			size_t free_slots = s->capacity - (__atomic_load_n(&s->reservations, __ATOMIC_RELAXED) & COUNT_MASK);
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