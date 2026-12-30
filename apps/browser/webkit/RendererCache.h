#pragma once
#include "../allocation_cache.h"
#include <string.h>

/* Cache only exact-size newlib backend allocations in the resident renderer.
 * The original Exec capability, including its bounds, survives every reuse.
 * Ordinary newlib allocations add a 48-byte header and 15 alignment
 * bytes. Cover every payload through 192 bytes, then multiples of eight
 * through 1024. Never round up a request or change its bounds. */
enum {
	RendererDenseEnd = 256,
	RendererSparseEnd = 1088,
	RendererDenseCount = RendererDenseEnd - 64,
	RendererBinCount = RendererDenseCount + (RendererSparseEnd - RendererDenseEnd) / 8
};
static CacheBin rendererBins[RendererBinCount];
#ifdef SPICEOS_WEBCORE_PROFILE
unsigned rendererCacheHits, rendererCacheMisses, rendererExecFrees;
unsigned long rendererAllocTicks, rendererFreeTicks;
static unsigned long RendererTicks(void)
{
#ifdef __riscv
	unsigned long ticks;
	__asm__ volatile("rdtime %0" : "=r"(ticks) :: "memory");
	return ticks;
#else
	return 0; /* Host cache tests do not emulate the guest timer. */
#endif
}
#endif

static CacheBin *RendererBin(size_t bytes)
{
	if(bytes >= 64 && bytes < RendererDenseEnd)
		return &rendererBins[bytes - 64];
	if(bytes >= RendererDenseEnd && bytes < RendererSparseEnd && (bytes & 7) == 7)
		return &rendererBins[RendererDenseCount + (bytes - RendererDenseEnd) / 8];
	return NULL;
}

void *__real_SpiceOSNewlibAllocVec(size_t);
void __real_SpiceOSNewlibFreeVec(void *);

static void ReleaseRendererBlock(void *block)
{
#ifdef SPICEOS_WEBCORE_PROFILE
	unsigned long start = RendererTicks();
#endif
	__real_SpiceOSNewlibFreeVec(block);
#ifdef SPICEOS_WEBCORE_PROFILE
	__atomic_fetch_add(&rendererFreeTicks, RendererTicks() - start, __ATOMIC_RELAXED);
	__atomic_fetch_add(&rendererExecFrees, 1, __ATOMIC_RELAXED);
#endif
}

static void TrimRendererCache(void)
{
	for(unsigned i = 0; i < RendererBinCount; ++i) 
	{
		for(unsigned n = 0; n < CACHE_LIMIT; ++n) 
		{
			void *block = TakeCached(&rendererBins[i]);
			if(!block)
				break;
			ReleaseRendererBlock(block);
		}
	}
}

void *__wrap_SpiceOSNewlibAllocVec(size_t bytes)
{
	CacheBin *bin = RendererBin(bytes);
	if(bin) 	
	{
		void *block = TakeCached(bin);
		if(block) 
		{
#ifdef SPICEOS_WEBCORE_PROFILE
			__atomic_fetch_add(&rendererCacheHits, 1, __ATOMIC_RELAXED);
#endif
			return block;
		}
	}
#ifdef SPICEOS_WEBCORE_PROFILE
	__atomic_fetch_add(&rendererCacheMisses, 1, __ATOMIC_RELAXED);
#endif
#ifdef SPICEOS_WEBCORE_PROFILE
	unsigned long start = RendererTicks();
#endif
	void *block = __real_SpiceOSNewlibAllocVec(bytes);
#ifdef SPICEOS_WEBCORE_PROFILE
	__atomic_fetch_add(&rendererAllocTicks, RendererTicks() - start, __ATOMIC_RELAXED);
#endif
	if(!block) 
	{
		TrimRendererCache();
		block = __real_SpiceOSNewlibAllocVec(bytes);
	}
	return block;
}

void __wrap_SpiceOSNewlibFreeVec(void *block)
{
	if(!block)
		return;
#ifdef __CHERI_PURE_CAPABILITY__
	size_t bytes = __builtin_cheri_length_get(block);
#else
	size_t bytes = RendererTestLength(block);
#endif
	CacheBin *bin = RendererBin(bytes);
	if(bin) 
	{
		unsigned slot = ReserveCached(bin);
		if(slot != CACHE_LIMIT) 
		{
			memset(block, 0, bytes);
			PublishCached(bin, slot, block);
			return;
		}
	}
	ReleaseRendererBlock(block);
}
