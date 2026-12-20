#pragma once

#ifdef SPICEOS_WEBCORE_PROFILE
#include <time.h>
#include <stdio.h>

// Linker wrapping keeps allocator probes local to this renderer image.
struct _reent;
extern "C" void* __real__realloc_r(_reent*, void*, size_t);
static unsigned reallocCalls;
static unsigned reallocMoves;

extern "C" void* __wrap__realloc_r(_reent* context, void* pointer, size_t bytes)
{
	auto* next = __real__realloc_r(context, pointer, bytes);
	__atomic_fetch_add(&reallocCalls, 1, __ATOMIC_RELAXED);
	if (pointer && next && pointer != next)
		__atomic_fetch_add(&reallocMoves, 1, __ATOMIC_RELAXED);
	return next;
}

class RendererProfile {
	static unsigned long now()
	{
		timespec t { };
		clock_gettime(CLOCK_MONOTONIC, &t);
		return t.tv_sec * 1000UL + t.tv_nsec / 1000000;
	}
	unsigned long start = now();
	unsigned calls = __atomic_load_n(&reallocCalls, __ATOMIC_RELAXED);
	unsigned moves = __atomic_load_n(&reallocMoves, __ATOMIC_RELAXED);
public:
	void phase(const char* label)
	{
		auto elapsed = now() - start;
		unsigned count = __atomic_load_n(&reallocCalls, __ATOMIC_RELAXED) - calls;
		unsigned moved = __atomic_load_n(&reallocMoves, __ATOMIC_RELAXED) - moves;
		printf("WebCore profile %s ms=%lu realloc=%u moved=%u\n", label, elapsed, count, moved);
		*this = RendererProfile { };
	}
};
#else
struct RendererProfile {
	void phase(const char*) { }
};
#endif
