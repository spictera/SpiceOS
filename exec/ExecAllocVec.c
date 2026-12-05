#include "memory_internal.h"
void *ExecAllocVec(size_t bytes, uint32_t flags)
{ return ExecMemoryAllocate(bytes, flags, MEM_KIND_VEC); }
