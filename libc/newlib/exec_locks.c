/* Task-owned, sleeping locks for newlib's retargetable locking ABI.
 * The short atomic gate protects ownership; it is never held across libc,
 * allocation, task lookup, or I/O. This is not an interrupt-handler API. */
#include "exec_locks.h"

#ifdef SPICEOS_NEWLIB_LOCK_HOST_TEST
	#include "../../tools/newlib_lock_host_abi.h"
#else
	#include <sys/lock.h>

	#ifndef _RETARGETABLE_LOCKING
		#error Newlib must be configured with retargetable locking
	#endif
#endif

#define STATIC_LOCK(name, rec) struct __lock name = {.recursive = rec}

STATIC_LOCK(__lock___sfp_recursive_mutex,1);
STATIC_LOCK(__lock___atexit_recursive_mutex,1);
STATIC_LOCK(__lock___at_quick_exit_mutex,0);
STATIC_LOCK(__lock___malloc_recursive_mutex,1);
STATIC_LOCK(__lock___env_recursive_mutex,1);
STATIC_LOCK(__lock___tz_mutex,0);
STATIC_LOCK(__lock___dd_hash_mutex,0);
STATIC_LOCK(__lock___arc4random_mutex,0);

static void Gate(_LOCK_T lock)
{ 
	while(__atomic_exchange_n(&lock->gate,1,__ATOMIC_ACQUIRE)) {} 
}

static void Ungate(_LOCK_T lock)
{ 
	__atomic_store_n(&lock->gate,0,__ATOMIC_RELEASE); 
}

static void Init(_LOCK_T *out,unsigned recursive)
{
	if(!out) SpiceOSNewlibLockFailure();

	_LOCK_T lock=SpiceOSNewlibLockAllocate(sizeof(*lock));

	if(!lock) SpiceOSNewlibLockFailure();

	lock->gate      = 0;
	lock->held      = 0;
	lock->owner     = NULL;
	lock->depth     = 0;
	lock->recursive = recursive;
	lock->dynamic   = 1;
	*out = lock;
}

void __retarget_lock_init(_LOCK_T *out)
{
	Init(out,0);
}

void __retarget_lock_init_recursive(_LOCK_T *out)
{
	Init(out,1);
}

static int Try(_LOCK_T lock,unsigned recursive)
{
	if(!lock||lock->recursive != recursive) SpiceOSNewlibLockFailure();

	void *task = SpiceOSNewlibLockTask();

	if(!task) SpiceOSNewlibLockFailure();

	int result = 0;
	Gate(lock);

	if(!lock->owner)
	{
		lock->owner = task;
		lock->depth = 1;
        __atomic_store_n(&lock->held,1,__ATOMIC_RELEASE);
		result=1;
	}
	else if(recursive && lock->owner == task)
	{
		if(lock->depth == SIZE_MAX) SpiceOSNewlibLockFailure();
		lock->depth++;
		result = 1;
	}

	Ungate(lock);

	return result;
}

int __retarget_lock_try_acquire(_LOCK_T lock)
{
	return Try(lock,0);
}

int __retarget_lock_try_acquire_recursive(_LOCK_T lock)
{
	return Try(lock,1);
}

static void Acquire(_LOCK_T lock,unsigned recursive)
{
    if(!lock || lock->recursive != recursive) SpiceOSNewlibLockFailure();
    for(;;) {
        if(Try(lock,recursive)) return;
        SpiceOSNewlibLockWait(&lock->held,1);
    }
}

void __retarget_lock_acquire(_LOCK_T lock)
{
    Acquire(lock,0);
}

void __retarget_lock_acquire_recursive(_LOCK_T lock)
{
	Acquire(lock,1);
}

static void Release(_LOCK_T lock,unsigned recursive)
{
	if(!lock||lock->recursive != recursive) SpiceOSNewlibLockFailure();

	void *task = SpiceOSNewlibLockTask();
	Gate(lock);

	if(!task||lock->owner != task||!lock->depth) SpiceOSNewlibLockFailure();
	unsigned released = !--lock->depth;
    if(released) {
        lock->owner = NULL;
        __atomic_store_n(&lock->held,0,__ATOMIC_RELEASE);
    }
    Ungate(lock);
    if(released) SpiceOSNewlibLockWake(&lock->held);
}

void __retarget_lock_release(_LOCK_T lock)
{
	Release(lock,0);
}

void __retarget_lock_release_recursive(_LOCK_T lock)
{
	Release(lock,1);
}

static void Close(_LOCK_T lock,unsigned recursive)
{
	/* The caller must stop all users before destroying a lock. */

	if(!lock||lock->recursive != recursive) SpiceOSNewlibLockFailure();

	Gate(lock);

	if(lock->owner||lock->depth||!lock->dynamic) SpiceOSNewlibLockFailure();

	Ungate(lock);
	SpiceOSNewlibLockFree(lock);
}

void __retarget_lock_close(_LOCK_T lock)
{
	Close(lock,0);
}

void __retarget_lock_close_recursive(_LOCK_T lock)
{
	Close(lock,1);
}
