/* Reentrant newlib allocation backed by Exec, with no libc heap or cache.
 * Exec serializes its allocator with preemption disabled; this bridge has no
 * shared mutable state and therefore needs no additional pool lock. */
#include "exec_alloc.h"
#include "../../exec/memory_page.h"
#include <stdint.h>
#include <errno.h>
#include <string.h>
#ifdef SPICEOS_NEWLIB_ALLOC_HOST_TEST
#include "../../tools/newlib_alloc_host_context.h"
#else
#include <reent.h>
#endif

typedef struct {
	void *base;
	size_t bytes, capacity, alignment;
} __attribute__((aligned(16))) Allocation;
_Static_assert(sizeof(Allocation) % _Alignof(max_align_t) == 0,
	"allocation prefix must preserve the C allocation alignment");

static void *Failure(struct _reent *context, int error)
{
	if (context) context->_errno = error;
	return NULL;
}

static void *Allocate(struct _reent *context, size_t bytes, size_t alignment)
{
	if (!alignment || (alignment & (alignment - 1)))
		return Failure(context, EINVAL);
	if (alignment < _Alignof(max_align_t)) alignment = _Alignof(max_align_t);
	size_t capacity = bytes ? bytes : 1;
	if (alignment - 1 > SIZE_MAX - sizeof(Allocation) ||
		capacity > SIZE_MAX - sizeof(Allocation) - (alignment - 1))
		return Failure(context, ENOMEM);
	void *base = SpiceOSNewlibAllocVec(capacity + sizeof(Allocation) + alignment - 1);
	if (!base) return Failure(context, ENOMEM);
#ifdef __CHERI_PURE_CAPABILITY__
	size_t address = __builtin_cheri_address_get(base);
#else
	size_t address = (uintptr_t)base;
#endif
	/* Compute only an offset as an integer; derive the payload from the original
	 * capability. Never reconstruct pointers from a bare integer address. */
	size_t padding = (0 - (address + sizeof(Allocation))) & (alignment - 1);
	unsigned char *payload = (unsigned char *)base + sizeof(Allocation) + padding;
	Allocation *header = (Allocation *)payload - 1;
	header->base = base;
	header->bytes = bytes;
	/* For ordinary allocations, retain the unused tail of the alignment
	 * allowance. It is already inside the requested Exec capability.
	 * Keep explicit over-alignment and page-rounded size contracts intact. */
	header->capacity = capacity;
	if (alignment == _Alignof(max_align_t))
		header->capacity += alignment - 1 - padding;
	header->alignment = alignment;
	return payload;
}

void *_malloc_r(struct _reent *context, size_t bytes)
{ 
	return Allocate(context, bytes, _Alignof(max_align_t)); 
}

void _free_r(struct _reent *context, void *pointer)
{
	(void)context;
	if (pointer) SpiceOSNewlibFreeVec(((Allocation *)pointer - 1)->base);
}

void *_calloc_r(struct _reent *context, size_t count, size_t bytes)
{
	if (bytes && count > SIZE_MAX / bytes) return Failure(context, ENOMEM);
	size_t total = count * bytes;
	void *pointer = _malloc_r(context, total);
	if (pointer) memset(pointer, 0, total);
	return pointer;
}

void *_realloc_r(struct _reent *context, void *pointer, size_t bytes)
{
	if (!pointer) return _malloc_r(context, bytes);
	if (!bytes) 
	{ 
		_free_r(context, pointer); 
		return NULL; 
	}
	Allocation *header = (Allocation *)pointer - 1;
	if (bytes <= header->capacity) 
	{
		header->bytes = bytes;
		return pointer;
	}
	void *replacement = Allocate(context, bytes, header->alignment);
	if (!replacement) return NULL; /* Original remains valid on failure. */
	memcpy(replacement, pointer, header->bytes);
	_free_r(context, pointer);
	return replacement;
}

void *_memalign_r(struct _reent *context, size_t alignment, size_t bytes)
{ 
	return Allocate(context, bytes, alignment); 
}

void *_valloc_r(struct _reent *context, size_t bytes)
{ 
	return Allocate(context, bytes, EXEC_MEMORY_PAGE_SIZE); 
}

void *_pvalloc_r(struct _reent *context, size_t bytes)
{
	if (bytes > SIZE_MAX - (EXEC_MEMORY_PAGE_SIZE - 1)) return Failure(context, ENOMEM);
	size_t rounded = bytes ? (bytes + EXEC_MEMORY_PAGE_SIZE - 1) & ~(size_t)(EXEC_MEMORY_PAGE_SIZE - 1) : EXEC_MEMORY_PAGE_SIZE;
	return Allocate(context, rounded, EXEC_MEMORY_PAGE_SIZE);
}

size_t _malloc_usable_size_r(struct _reent *context, void *pointer)
{
	(void)context;
	return pointer ? ((Allocation *)pointer - 1)->capacity : 0;
}

int _malloc_trim_r(struct _reent *context, size_t pad)
{
	(void)context; (void)pad;
	/* All freed storage is already returned to Exec; no libc reserve exists. */
	return 0;
}
