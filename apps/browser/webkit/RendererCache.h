#pragma once
#include "../allocation_cache.h"
#include <string.h>

/* Cache only exact-size newlib backend allocations in the resident renderer.
 * The original Exec capability, including its bounds, survives every reuse.
 * Ordinary newlib allocations add a 48-byte header and 15 alignment
 * bytes. Keep small requests and larger word-sized payloads in 112 bins. */
enum { RendererBinCount = 112 };
static CacheBin rendererBins[RendererBinCount];
#ifdef SPICEOS_WEBCORE_PROFILE
unsigned rendererCacheHits, rendererCacheMisses;
#endif

static CacheBin *RendererBin(size_t bytes)
{
	if(bytes >= 64 && bytes < 128)
		return &rendererBins[bytes - 64];
	if(bytes >= 128 && bytes < 512 && (bytes & 7) == 7)
		return &rendererBins[64 + (bytes - 128) / 8];
	return NULL;
}

void *__real_SpiceOSNewlibAllocVec(size_t);
void __real_SpiceOSNewlibFreeVec(void *);

static void TrimRendererCache(void)
{
	for(unsigned i = 0; i < RendererBinCount; ++i) 
	{
		for(unsigned n = 0; n < CACHE_LIMIT; ++n) 
		{
			void *block = TakeCached(&rendererBins[i]);
			if(!block)
				break;
			__real_SpiceOSNewlibFreeVec(block);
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
	void *block = __real_SpiceOSNewlibAllocVec(bytes);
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
	__real_SpiceOSNewlibFreeVec(block);
}
