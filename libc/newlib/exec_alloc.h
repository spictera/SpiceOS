#ifndef SPICEOS_NEWLIB_EXEC_ALLOC_H
#define SPICEOS_NEWLIB_EXEC_ALLOC_H
#include <stddef.h>
struct _reent;
/* One allocator family. Each returned capability must be passed back unchanged;
 * its bounds include the private prefix needed to recover the Exec allocation. */
void *_malloc_r(struct _reent *, size_t);
void *_calloc_r(struct _reent *, size_t, size_t);
void *_realloc_r(struct _reent *, void *, size_t);
void _free_r(struct _reent *, void *);
void *_memalign_r(struct _reent *, size_t, size_t);
void *_valloc_r(struct _reent *, size_t);
void *_pvalloc_r(struct _reent *, size_t);
size_t _malloc_usable_size_r(struct _reent *, void *);
int _malloc_trim_r(struct _reent *, size_t);
/* Native backend uses the current task's Exec interface. Tests can substitute
 * this boundary without modifying the allocator or introducing a second heap. */
void *SpiceOSNewlibAllocVec(size_t);
void SpiceOSNewlibFreeVec(void *);
#endif
