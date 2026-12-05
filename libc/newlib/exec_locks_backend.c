#include "exec_locks.h"
#include <reent.h>
#include <exec/execbase.h>
#include <proto/exec.h>

#include "exec_io.h"
void *SpiceOSNewlibLockTask(void){return __getreent();}
void *SpiceOSNewlibLockAllocate(size_t size){return AllocVec(size,MEMF_ANY);}
void SpiceOSNewlibLockFree(void *lock)
{ 
	if(!FreeVec(lock)) SpiceOSNewlibLockFailure();
}

_Noreturn void SpiceOSNewlibLockFailure(void)
{
	SpiceOSNewlibDiagnostic("newlib check failed: retargetable lock contract\r\n");
	for(;;)__asm__ volatile("wfi");
}

void SpiceOSNewlibLockWait(volatile uint32_t *word,uint32_t expected)
{
    if(GetSysBase()->library.version<EXEC_WAIT_WORD_LIBRARY_VERSION ||
       WaitWord(word,expected)<0) SpiceOSNewlibLockFailure();
}
void SpiceOSNewlibLockWake(volatile uint32_t *word)
{
    if(GetSysBase()->library.version<EXEC_WAIT_WORD_LIBRARY_VERSION)
        SpiceOSNewlibLockFailure();
    WakeWord(word,~0u);
}
