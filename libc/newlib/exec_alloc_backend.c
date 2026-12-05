#include "exec_alloc.h"
#include <exec/execbase.h>
#include <proto/exec.h>
#include "exec_io.h"

void *SpiceOSNewlibAllocVec(size_t bytes)
{ 
	return AllocVec(bytes, MEMF_ANY); 
}

void SpiceOSNewlibFreeVec(void *pointer)
{
	/* Every block must be returned with the exact original Exec capability. */
	if (!FreeVec(pointer)) 
	{
		SpiceOSNewlibDiagnostic("newlib: Exec rejected allocator ownership\r\n");
		for (;;) __asm__ volatile("wfi");
	}
}
