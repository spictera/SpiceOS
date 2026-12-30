#include <assert.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../apps/browser/webkit/RendererFill.h"

#include "../apps/browser/webkit/RendererCopy.h"

static void TestRendererCopy(void)
{
	_Alignas(16) unsigned char src[288], actual[288], expected[288];
	for (size_t i = 0; i < sizeof src; ++i)
		src[i] = (unsigned char)(i * 73);
	for (size_t from = 0; from < 16; ++from)
		for (size_t to = 0; to < 16; ++to)
			for (size_t n = 0; n <= 256; ++n) {
				memset(actual, 0x5a, sizeof actual);
				memset(expected, 0x5a, sizeof expected);
				memcpy(expected + to, src + from, n);
				assert(RendererCopy(actual + to, src + from, n) == actual + to);
				assert(!memcmp(actual, expected, sizeof actual));
			}
}

static void TestRendererFill(void)
{
	_Alignas(16) unsigned char actual[1056], expected[1056];
	const int values[] = {0, 0x7f, -1, 0x1234, -257};
	for (size_t i = 0; i < sizeof values / sizeof *values; ++i) {
		for (size_t offset = 0; offset < 16; ++offset) {
			for (size_t length = 0; length <= 1024; ++length) {
				memset(actual, 0x5a, sizeof actual);
				memset(expected, 0x5a, sizeof expected);
				memset(expected + offset, values[i], length);
				assert(RendererFill(actual + offset, values[i], length) == actual + offset);
				assert(!memcmp(actual, expected, sizeof actual));
			}
		}
	}
}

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
	static const size_t sizes[] = {64, 70, 128, 191, 255, 263, 575, 1087, 1088};
	for (unsigned i = 0; i < 4096; ++i) {
		size_t bytes = sizes[i % (sizeof sizes / sizeof *sizes)];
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
	TestRendererCopy();
	TestRendererFill();
	// No two request sizes may share a bin, even on the sparse tail.
	unsigned bins = 0;
	for (size_t size = 0; size <= 2048; ++size) {
		CacheBin *bin = RendererBin(size);
		assert(!!bin == (size >= 64 && (size <= 255 || (size <= 1087 && size % 8 == 7))));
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
	// Every bin must return its own exact capability after a mixed burst.
	limit = 10000;
	void *samples[RendererBinCount];
	for (size_t size = 64; size < RendererSparseEnd; ++size) {
		CacheBin *bin = RendererBin(size);
		if (bin) {
			void *block = __wrap_SpiceOSNewlibAllocVec(size);
			assert(block);
			samples[bin - rendererBins] = block;
			__wrap_SpiceOSNewlibFreeVec(block);
		}
	}
	assert(live == RendererBinCount);
	for (size_t size = RendererSparseEnd; size-- > 64;) {
		CacheBin *bin = RendererBin(size);
		if (bin) {
			void *block = __wrap_SpiceOSNewlibAllocVec(size);
			assert(block == samples[bin - rendererBins] && RendererTestLength(block) == size);
			__wrap_SpiceOSNewlibFreeVec(block);
		}
	}
	TrimRendererCache();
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
