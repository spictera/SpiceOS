#pragma once
#include <stddef.h>

enum { CACHE_LIMIT = 8 };

/* Each occupied bit reserves one pointer slot until its consumer has
 * copied the capability. Only published slots have a ready bit. */
typedef struct {
	unsigned occupied,ready;
	void *slots[CACHE_LIMIT];
} CacheBin;
_Static_assert(CACHE_LIMIT < sizeof(unsigned)*8, "Cache mask overflow");
_Static_assert(__atomic_always_lock_free(sizeof(unsigned),0), "Cache needs lock-free masks");
/* Try each candidate at most once. A preempted task holds only its
 * own slot and cannot prevent other allocations or releases. */
static void *TakeCached(CacheBin *bin)
{
	unsigned candidates = __atomic_load_n(&bin->ready,__ATOMIC_RELAXED);
	while(candidates)
	{
		unsigned slot = __builtin_ctz(candidates);
		unsigned bit = 1u << slot;
		if(__atomic_fetch_and(&bin->ready,~bit,__ATOMIC_ACQUIRE) & bit)
		{
			void *a = bin->slots[slot];
			bin->slots[slot] = NULL;
			__atomic_fetch_and(&bin->occupied,~bit,__ATOMIC_RELEASE);
			return a;
		}
		candidates &= ~bit;
	}
	return NULL;
}

static unsigned ReserveCached(CacheBin *bin)
{
	unsigned candidates = ((1u << CACHE_LIMIT)-1) & ~__atomic_load_n(&bin->occupied,__ATOMIC_RELAXED);
	while(candidates)
	{
		unsigned slot = __builtin_ctz(candidates);
		unsigned bit = 1u << slot;
		if(!(__atomic_fetch_or(&bin->occupied,bit,__ATOMIC_ACQUIRE) & bit))
			return slot;
		candidates &= ~bit;
	}
	return CACHE_LIMIT;
}

static void PublishCached(CacheBin *bin,unsigned slot,void *block)
{
	bin->slots[slot] = block;
	__atomic_fetch_or(&bin->ready,1u << slot,__ATOMIC_RELEASE);
}
