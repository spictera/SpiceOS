#include <assert.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static _Atomic unsigned live;
static unsigned limit = 10000;
static size_t RendererTestLength(void *block) { return ((size_t *)block)[-1]; }
#define SPICEOS_WEBCORE_PROFILE
#include "../apps/browser/webkit/RendererCache.h"

void *__real_SpiceOSNewlibAllocVec(size_t bytes)
{
	if (live >= limit)
		return NULL;
	size_t *header = calloc(1, sizeof(size_t) + bytes);
	assert(header);
	++live;
	*header = bytes;
	return header + 1;
}

void __real_SpiceOSNewlibFreeVec(void *block)
{
	assert(live);
	--live;
	free((size_t *)block - 1);
}

static void *Worker(void *unused)
{
	(void)unused;
	for (unsigned i = 0; i < 4096; ++i) {
		size_t bytes = 64 + (i % 7);
		unsigned char *block = __wrap_SpiceOSNewlibAllocVec(bytes);
		assert(block && RendererTestLength(block) == bytes);
		for (size_t j = 0; j < bytes; ++j)
			assert(!block[j]);
		memset(block, 0x7a, bytes);
		__wrap_SpiceOSNewlibFreeVec(block);
		if (!(i % 251))
			TrimRendererCache();
	}
	return NULL;
}

int main(void)
{
	// No two request sizes may share a bin, even on the sparse tail.
	unsigned bins = 0;
	for (size_t size = 0; size <= 1024; ++size) {
		CacheBin *bin = RendererBin(size);
		if (bin)
			assert(bin == &rendererBins[bins++]);
	}
	assert(bins == RendererBinCount && !RendererBin((size_t)-1));
	void *blocks[CACHE_LIMIT + 2];
	for (unsigned i = 0; i < CACHE_LIMIT + 2; ++i)
		blocks[i] = __wrap_SpiceOSNewlibAllocVec(511);
	for (unsigned i = 0; i < CACHE_LIMIT + 2; ++i)
		__wrap_SpiceOSNewlibFreeVec(blocks[i]);
	assert(live == CACHE_LIMIT);
	void *p = __wrap_SpiceOSNewlibAllocVec(511);
	assert(p == blocks[0] && rendererCacheHits == 1);
	__wrap_SpiceOSNewlibFreeVec(p);
	limit = CACHE_LIMIT;
	p = __wrap_SpiceOSNewlibAllocVec(513);
	assert(p && live == 1);
	__wrap_SpiceOSNewlibFreeVec(p);
	assert(!live);
	limit = 0;
	assert(!__wrap_SpiceOSNewlibAllocVec(70));
	limit = 10000;
	pthread_t threads[8];
	for (unsigned i = 0; i < 8; ++i)
		assert(!pthread_create(&threads[i], NULL, Worker, NULL));
	for (unsigned i = 0; i < 8; ++i)
		assert(!pthread_join(threads[i], NULL));
	TrimRendererCache();
	assert(!live);
	printf("PASS: renderer cache reuse=%u backend=%u, exact lengths, zeroing and concurrent trim\n",
		rendererCacheHits, rendererCacheMisses);
}
