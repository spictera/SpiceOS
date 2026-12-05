#include "memory_internal.h"
int ExecFreeMem(void *p, size_t bytes)
{ return ExecMemoryFree(p, bytes, MEM_KIND_MEM); }
