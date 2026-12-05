#include "memory_internal.h"
int ExecFreeVec(void *p)
{ return ExecMemoryFree(p, 0, MEM_KIND_VEC); }
