#include "exec_context.h"
#include "exec_pthread_internal.h"
#include "exec_io.h"
#include <reent.h>
#include <string.h>
#include <exec/execbase.h>
#include <proto/exec.h>

#ifndef __DYNAMIC_REENT__
	#error The runtime and all newlib wrappers require dynamic reentrancy
#endif

static unsigned char runtime_key;
struct RuntimeContext { 
	struct _reent reent; void *resources; uint32_t thread_id; void *thread_values;
	bool crashing;
};

static void Cleanup(void *value)
{
	struct _reent *context=value;

	/* Exec keeps this value discoverable during cleanup, so callback code
	 * using ordinary libc still resolves to the same context. */

	SpiceOSNewlibOnceAbandon();
	SpiceOSNewlibThreadValuesCleanup(&((struct RuntimeContext *)context)->thread_values);
	_reclaim_reent(context);
	SpiceOSNewlibIOCleanup(((struct RuntimeContext *)context)->resources);

	if (!FreeVec(context)) 
	{
		SpiceOSNewlibDiagnostic("newlib check failed: context ownership rejection\r\n");
		for (;;) __asm__ volatile("wfi");
	}
}

static int Available(void)
{ 
	return GetSysBase()->library.version >= EXEC_TASK_JOIN_LIBRARY_VERSION;
}

int SpiceOSNewlibTaskInit(void)
{
	if (!Available()) return 0;
	if (GetTaskStorage(&runtime_key)) return 1;

	struct _reent *context = AllocVec(sizeof(struct RuntimeContext),MEMF_CLEAR);

	if (!context) return 0;

	_REENT_INIT_PTR(context);

	if (!SetTaskStorage(&runtime_key,context,Cleanup)) 
	{ 
		FreeVec(context);
		return 0; 
	}
	return 1;
}

struct _reent *__getreent(void)
{
	if (Available()) 
	{
		struct _reent *context = GetTaskStorage(&runtime_key);
		if (context) return context;
		if (SpiceOSNewlibTaskInit()) return GetTaskStorage(&runtime_key);
	}

	/* Ordinary libc cannot report errno if errno storage could not be created.
	 * Fail explicitly instead of leaking state through a global fallback. */

	SpiceOSNewlibDiagnostic("newlib check failed: task context initialization failed\r\n");
	for (;;) __asm__ volatile("wfi");
}

int SpiceOSNewlibTaskFini(void)
{ 
	return Available() ? ReleaseTaskStorage(&runtime_key) : 0; 
}

void SpiceOSNewlibMarkTaskCrashing(void)
{
	struct RuntimeContext *context = Available() ? GetTaskStorage(&runtime_key) : NULL;
	if (context) context->crashing = true;
}

bool SpiceOSNewlibTaskIsCrashing(void)
{
	struct RuntimeContext *context = Available() ? GetTaskStorage(&runtime_key) : NULL;
	return context && context->crashing;
}

void **SpiceOSNewlibResourceSlot(void)
{ 
	return &((struct RuntimeContext *)__getreent())->resources; 
}

uint32_t *SpiceOSNewlibThreadIdentitySlot(void)
{
	return &((struct RuntimeContext *)__getreent())->thread_id;
}

void **SpiceOSNewlibThreadValuesSlot(void)
{
    return &((struct RuntimeContext *)__getreent())->thread_values;
}
