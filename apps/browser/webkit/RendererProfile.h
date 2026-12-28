#pragma once

#ifdef SPICEOS_WEBCORE_PROFILE
#include <time.h>
#include <stdio.h>

// Linker wrapping keeps allocator probes local to this renderer image.
struct _reent;
extern "C" void* __real__realloc_r(_reent*, void*, size_t);
extern "C" size_t spiceOSSharedResponseBytes();
static unsigned reallocCalls;
static unsigned reallocMoves;
static unsigned long reallocTime;

static unsigned long profileMicroseconds()
{
	timespec t { };
	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec * 1000000UL + t.tv_nsec / 1000;
}

extern "C" void* __wrap__realloc_r(_reent* context, void* pointer, size_t bytes)
{
	auto start = profileMicroseconds();
	auto* next = __real__realloc_r(context, pointer, bytes);
	__atomic_fetch_add(&reallocTime, profileMicroseconds() - start, __ATOMIC_RELAXED);
	__atomic_fetch_add(&reallocCalls, 1, __ATOMIC_RELAXED);
	if (pointer && next && pointer != next)
		__atomic_fetch_add(&reallocMoves, 1, __ATOMIC_RELAXED);
	return next;
}

extern "C" {
#include "port/resources/SpiceOSFetch.h"
#include "port/resources/SpiceOSGzip.h"
int __real_spiceOSFetchURL(const char*, char**, HttpResult*);
int __real_BrowserGzipDecode(const void*, size_t, void*, size_t, size_t*);
}

static unsigned long profileMilliseconds()
{
	return profileMicroseconds() / 1000;
}

// The speculative stylesheet worker can inflate alongside the renderer.
static unsigned long fetchTime;
static unsigned long gzipTime;
static unsigned fetchCount;
static unsigned gzipCount;

extern "C" int __wrap_BrowserGzipDecode(const void* input, size_t length, void* out, size_t limit, size_t* written)
{
	auto start = profileMilliseconds();
	int result = __real_BrowserGzipDecode(input, length, out, limit, written);
	__atomic_fetch_add(&gzipTime, profileMilliseconds() - start, __ATOMIC_RELAXED);
	__atomic_fetch_add(&gzipCount, 1, __ATOMIC_RELAXED);
	return result;
}

extern "C" int __wrap_spiceOSFetchURL(const char* url, char** body, HttpResult* result)
{
	auto start = profileMilliseconds();
	int status = fetchWithBudget(url, body, result);
	fetchTime += profileMilliseconds() - start;
	++fetchCount;
	return status;
}

#ifdef SPICEOS_COMPLETION_PROFILE
#include "CompletionProfile.h"
#endif

extern "C" unsigned rendererCacheHits, rendererCacheMisses, rendererExecFrees;
extern "C" unsigned long rendererAllocTicks, rendererFreeTicks;

class RendererProfile {
	unsigned frees = __atomic_load_n(&rendererExecFrees, __ATOMIC_RELAXED);
	unsigned long allocating = __atomic_load_n(&rendererAllocTicks, __ATOMIC_RELAXED);
	unsigned long freeing = __atomic_load_n(&rendererFreeTicks, __ATOMIC_RELAXED);
	unsigned hits = __atomic_load_n(&rendererCacheHits, __ATOMIC_RELAXED);
	unsigned misses = __atomic_load_n(&rendererCacheMisses, __ATOMIC_RELAXED);
#ifdef SPICEOS_COMPLETION_PROFILE
	CompletionProfile::Snapshot stages;
#endif
	size_t shared = spiceOSSharedResponseBytes();
	unsigned requests = fetchCount;
	unsigned decodes = __atomic_load_n(&gzipCount, __ATOMIC_RELAXED);
	unsigned long fetching = fetchTime;
	unsigned long decoding = __atomic_load_n(&gzipTime, __ATOMIC_RELAXED);
	unsigned long start = profileMilliseconds();
	unsigned calls = __atomic_load_n(&reallocCalls, __ATOMIC_RELAXED);
	unsigned long reallocating = __atomic_load_n(&reallocTime, __ATOMIC_RELAXED);
	unsigned moves = __atomic_load_n(&reallocMoves, __ATOMIC_RELAXED);
public:
	void phase(const char* label)
	{
		auto elapsed = profileMilliseconds() - start;
		unsigned count = __atomic_load_n(&reallocCalls, __ATOMIC_RELAXED) - calls;
		unsigned moved = __atomic_load_n(&reallocMoves, __ATOMIC_RELAXED) - moves;
		RendererProfile next;
		printf("WebCore allocations %s reused=%u exec=%u\n", label, next.hits - hits, next.misses - misses);
		printf("WebCore heap %s alloc_us=%lu free_us=%lu frees=%u\n", label,
			(next.allocating - allocating) / 10, (next.freeing - freeing) / 10, next.frees - frees);
		printf("WebCore profile %s ms=%lu realloc=%u moved=%u realloc_us=%lu requests=%u fetch_ms=%lu gzip_calls=%u gzip_ms=%lu shared_bytes=%zu\n",
			label, elapsed, count, moved, next.reallocating - reallocating, fetchCount - requests, fetchTime - fetching, next.decodes - decodes, next.decoding - decoding, next.shared - shared);
#ifdef SPICEOS_COMPLETION_PROFILE
		stages.report(label);
#endif
		*this = next;
	}
};
#else
struct RendererProfile {
	void phase(const char*) { }
};
#endif
