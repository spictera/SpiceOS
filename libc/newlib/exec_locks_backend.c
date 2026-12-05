#include "exec_locks.h"
#include <reent.h>
#include <exec/execbase.h>
#include <proto/exec.h>

#include "exec_io.h"
void *SasosNewlibLockTask(void){return __getreent();}
void *SasosNewlibLockAllocate(size_t size){return AllocVec(size,MEMF_ANY);}
void SasosNewlibLockFree(void *lock)
{ 
	if(!FreeVec(lock)) SasosNewlibLockFailure(); 
}

_Noreturn void SasosNewlibLockFailure(void)
{
	SasosNewlibDiagnostic("newlib check failed: retargetable lock contract\r\n");
	for(;;)__asm__ volatile("wfi");
}

void SasosNewlibLockWait(volatile uint32_t *word,uint32_t expected)
{
    if(GetSysBase()->library.version<EXEC_WAIT_WORD_LIBRARY_VERSION ||
       WaitWord(word,expected)<0) SasosNewlibLockFailure();
}
void SasosNewlibLockWake(volatile uint32_t *word)
{
    if(GetSysBase()->library.version<EXEC_WAIT_WORD_LIBRARY_VERSION)
        SasosNewlibLockFailure();
    WakeWord(word,~0u);
}
