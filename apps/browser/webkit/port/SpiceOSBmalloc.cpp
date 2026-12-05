#include "bmalloc.h"

namespace bmalloc::api {

bool isEnabled(HeapKind)
{
	return false;
}

void* mallocOutOfLine(size_t size, CompactAllocationMode mode, HeapKind kind)
{
	return malloc(size, mode, kind);
}

void freeOutOfLine(void* object, HeapKind kind)
{
	free(object, kind);
}

void* tryReallocOutOfLine(void* object, size_t size)
{
	return tryRealloc(object, size, CompactAllocationMode::NonCompact);
}

void* reallocOutOfLine(void* object, size_t size)
{
	return realloc(object, size, CompactAllocationMode::NonCompact);
}

void* tryLargeZeroedMemalignVirtual(size_t alignment, size_t size, CompactAllocationMode mode, HeapKind kind)
{
	constexpr size_t pageSize = 4096;
	RELEASE_BASSERT(isPowerOfTwo(alignment));
	if (size > SIZE_MAX - (pageSize - 1))
		return nullptr;
	return tryZeroedMemalign(max(alignment, pageSize), roundUpToMultipleOf<pageSize>(size), mode, kind);
}

void freeLargeVirtual(void* object, size_t, HeapKind kind)
{
	free(object, kind);
}

// SPICEOS allocations have physical backing from allocation through free.
void commitAlignedPhysical(void*, size_t, HeapKind) { }

void decommitAlignedPhysical(void* object, size_t size, HeapKind)
{
	if (size)
		::memset(object, 0, size);
}

void scavengeThisThread() { }
void scavenge() { }
void enableMiniMode(bool) { }
void disableScavenger() { }
void forceEnablePGM(uint16_t) { }

}
