/* Pthread compatibility over Exec task ownership and address waits. No new
 * scheduler or integer-encoded pointers. Registry gates protect only metadata;
 * references pin objects across sleeping calls and native wake operations. */
#include "exec_time.h"
#include "exec_pthread.h"
#include "exec_pthread_internal.h"
#include <errno.h>
#include <limits.h>
#include <stdint.h>
#include <exec/execbase.h>
#include <exec/wait_word.h>
#include <proto/exec.h>

struct Mutex {
	struct Mutex *next;
	uint32_t id,held;
	Task_t *owner;
	unsigned depth,refs,condition_waiters;
	int type;
};

struct Waiter {
	struct Waiter *next;
	uint32_t notified;
};

struct Condition {
	struct Condition *next;
	uint32_t id;
	clockid_t clock;
	unsigned refs,waiting;
	struct Mutex *bound;
	struct Waiter *head,*tail;
};

static struct Mutex *mutexes;
static struct Condition *conditions;
static uint32_t registry_gate,mutex_id,condition_id;

static void Gate(void)
{
	while(__atomic_exchange_n(&registry_gate,1,__ATOMIC_ACQUIRE)) {}
}

static void Ungate(void)
{
	__atomic_store_n(&registry_gate,0,__ATOMIC_RELEASE);
}

static struct Mutex **FindMutex(uint32_t id)
{
	struct Mutex **link = &mutexes;
	while(*link && (*link)->id != id) link = &(*link)->next;
	return link;
}

static struct Condition **FindCondition(uint32_t id)
{
	struct Condition **link = &conditions;
	while(*link && (*link)->id != id) link = &(*link)->next;
	return link;
}

/* A zero handle is destroyed/invalid; UINT32_MAX is newlib's static initializer.
 * IDs never wrap or get reused. Allocation stays outside the registry gate. */
static int ResolveMutex(pthread_mutex_t *handle,struct Mutex **out)
{
	if(!handle)return EINVAL;
	if(GetSysBase()->library.version<EXEC_TASK_JOIN_LIBRARY_VERSION)return ENOSYS;
	struct Mutex *candidate=NULL;
	for(;;)
	{
		Gate();
		if(*handle==PTHREAD_MUTEX_INITIALIZER && candidate)
		{
			if(mutex_id==UINT32_MAX-1)
			{
				Ungate();
				FreeVec(candidate);
				return EAGAIN;
			}
			candidate->id   =++mutex_id;
			candidate->type = PTHREAD_MUTEX_NORMAL;
			candidate->next = mutexes;
			mutexes = candidate;
			*handle = candidate->id;
			candidate = NULL;
		}
		if(*handle!=PTHREAD_MUTEX_INITIALIZER)
		{
			struct Mutex *mutex = *FindMutex(*handle);
			if(mutex) mutex->refs++;

			Ungate();
			if(candidate) FreeVec(candidate);
			if(!mutex) return EINVAL;

			*out = mutex;
			return 0;
		}
		Ungate();
		candidate=AllocVec(sizeof(*candidate),MEMF_CLEAR);
		if(!candidate) return ENOMEM;
	}
}

static int ResolveCondition(pthread_cond_t *handle,struct Condition **out)
{
	if(!handle)return EINVAL;
	if(GetSysBase()->library.version<EXEC_TASK_JOIN_LIBRARY_VERSION)return ENOSYS;
	struct Condition *candidate = NULL;
	for(;;)
	{
		Gate();
		if(*handle == PTHREAD_COND_INITIALIZER && candidate)
		{
			if(condition_id == UINT32_MAX-1)
			{
				Ungate();
				FreeVec(candidate);
				return EAGAIN;
			}
			candidate->id   =++condition_id;
			candidate->clock = CLOCK_REALTIME;
			candidate->next = conditions;
			conditions = candidate;
			*handle = candidate->id;
			candidate = NULL;
		}
		if(*handle!=PTHREAD_COND_INITIALIZER)
		{
			struct Condition *condition = *FindCondition(*handle);
			if(condition) condition->refs++;

			Ungate();

			if(candidate) FreeVec(candidate);
			if(!condition) return EINVAL;

			*out = condition;
			return 0;
		}
		Ungate();
		candidate = AllocVec(sizeof(*candidate),MEMF_CLEAR);

		if(!candidate) return ENOMEM;
	}
}

static void DropMutex(struct Mutex *mutex)
{
	Gate();
	mutex->refs--;
	Ungate();
}

static void DropCondition(struct Condition *condition)
{
	Gate();
	condition->refs--;
	Ungate();
}

static int ValidType(int type)
{
	return type == PTHREAD_MUTEX_NORMAL || type == PTHREAD_MUTEX_RECURSIVE ||
		type == PTHREAD_MUTEX_ERRORCHECK || type == PTHREAD_MUTEX_DEFAULT;
}

int pthread_mutexattr_init(pthread_mutexattr_t *attr)
{
	if(!attr) return EINVAL;
	*attr=(pthread_mutexattr_t) {
		.is_initialized= 1 
	};
	return 0;
}

int pthread_mutexattr_destroy(pthread_mutexattr_t *attr)
{
	if(!attr || !attr->is_initialized) return EINVAL;
	attr->is_initialized = 0;
	return 0;
}

int pthread_mutexattr_settype(pthread_mutexattr_t *attr,int type)
{
	if(!attr || !attr->is_initialized || !ValidType(type)) return EINVAL;
#ifdef _UNIX98_THREAD_MUTEX_ATTRIBUTES
	attr->type      = type;
	attr->recursive = type == PTHREAD_MUTEX_RECURSIVE;
#else
	attr->recursive = type;
#endif
	return 0;
}

int pthread_mutexattr_gettype(const pthread_mutexattr_t *attr,int *type)
{
	if(!attr || !attr->is_initialized || !type)return EINVAL;
#ifdef _UNIX98_THREAD_MUTEX_ATTRIBUTES
	*type = attr->type;
#else
	*type = attr->recursive;
#endif
	return 0;
}

int pthread_mutexattr_setpshared(pthread_mutexattr_t *attr,int shared)
{
	if(!attr || !attr->is_initialized || (shared!=0 && shared!=1))return EINVAL;
	return shared?ENOTSUP:0;
}

int pthread_mutexattr_getpshared(const pthread_mutexattr_t *attr,int *shared)
{
	if(!attr || !attr->is_initialized || !shared)return EINVAL;

	*shared = 0;
	return 0;
}

int pthread_mutex_init(pthread_mutex_t *handle,const pthread_mutexattr_t *attr)
{
	if(!handle)return EINVAL;
	int type=PTHREAD_MUTEX_NORMAL;
	if(attr)
	{
		int error = pthread_mutexattr_gettype(attr,&type);
		if(error || !ValidType(type))return EINVAL;
	}
#ifdef _POSIX_THREAD_PROCESS_SHARED
	if(attr && attr->process_shared)return ENOTSUP;
#endif
	struct Mutex *mutex = AllocVec(sizeof(*mutex),MEMF_CLEAR);

	if(!mutex)return ENOMEM;

	mutex->type = type == PTHREAD_MUTEX_DEFAULT ? PTHREAD_MUTEX_NORMAL : type;

	Gate();

	if(mutex_id == UINT32_MAX-1)
	{
		Ungate();
		FreeVec(mutex);
		return EAGAIN;
	}
	mutex->id   =++mutex_id;
	mutex->next = mutexes;
	mutexes = mutex;
	*handle = mutex->id;

	Ungate();

	return 0;
}
int pthread_mutex_destroy(pthread_mutex_t *handle)
{
	if(!handle)return EINVAL;

	Gate();

	if(*handle == PTHREAD_MUTEX_INITIALIZER)
	{
		*handle = 0;
		Ungate();
		return 0;
	}

	struct Mutex **link = FindMutex(*handle),*mutex=*link;

	if(!mutex)
	{
		Ungate();
		return EINVAL;
	}
	if(mutex->owner || mutex->refs || mutex->condition_waiters)
	{
		Ungate();
		return EBUSY;
	}
	*link = mutex->next;
	*handle = 0;

	Ungate();
	FreeVec(mutex);

	return 0;
}

static int Acquire(struct Mutex *mutex,int attempt,const struct timespec *absolute)
{
	Task_t *task = GetCurrentTask();
	for(;;)
	{
		Gate();
		if(!mutex->owner)
		{
			mutex->owner = task;
			mutex->depth = 1;
			__atomic_store_n(&mutex->held,1,__ATOMIC_RELEASE);Ungate();return 0;
		}
		if(mutex->owner == task && mutex->type == PTHREAD_MUTEX_RECURSIVE)
		{
			if(mutex->depth == UINT_MAX)
			{
				Ungate();
				return EAGAIN;
			}

			mutex->depth++;
			Ungate();

			return 0;
		}
		if(attempt)
		{
			Ungate();
			return EBUSY;
		}
		if(mutex->owner == task && mutex->type == PTHREAD_MUTEX_ERRORCHECK)
		{
			Ungate();
			return EDEADLK;
		}
		Ungate();
		int result;
		if(absolute)
		{
			if(absolute->tv_nsec < 0 || absolute->tv_nsec >= 1000000000)return EINVAL;
			uint64_t deadline;
			int error = SpiceOSNewlibDeadlineTicks(CLOCK_REALTIME,absolute,&deadline);
			if(error)return error;
			result = WaitWordUntil(&mutex->held,1,deadline);
			if(result == EXEC_WAIT_TIMEOUT)
			{
				error = SpiceOSNewlibDeadlineTicks(CLOCK_REALTIME,absolute,&deadline);
				if(error)return error;
			}
		}
		else result = WaitWord(&mutex->held,1);
		if(result < 0)return EINVAL;
	}
}

static int LockMutex(pthread_mutex_t *handle,int attempt,const struct timespec *absolute)
{
	struct Mutex *mutex;
	int error = ResolveMutex(handle,&mutex);

	if(error)return error;

	error = Acquire(mutex,attempt,absolute);
	DropMutex(mutex);

	return error;
}

int pthread_mutex_lock(pthread_mutex_t *handle)
{
	return LockMutex(handle,0,NULL);
}

int pthread_mutex_trylock(pthread_mutex_t *handle)
{
	return LockMutex(handle,1,NULL);
}

int pthread_mutex_timedlock(pthread_mutex_t *handle,const struct timespec *absolute)
{
	if(!absolute)return EINVAL;
	if(GetSysBase()->library.version < EXEC_TIMED_WAIT_LIBRARY_VERSION)return ENOSYS;
	return LockMutex(handle,0,absolute);
}

int pthread_mutex_unlock(pthread_mutex_t *handle)
{
	struct Mutex *mutex;
	int error = ResolveMutex(handle,&mutex);

	if(error)return error;

	Task_t *task = GetCurrentTask();

	Gate();

	if(mutex->owner != task)
	{
		Ungate();
		DropMutex(mutex);
		return EPERM;
	}

	unsigned released=!--mutex->depth;

	if(released)
	{
		mutex->owner = NULL;
		__atomic_store_n(&mutex->held,0,__ATOMIC_RELEASE);
	}

	Ungate();

	if(released)WakeWord(&mutex->held,~0u);

	DropMutex(mutex);

	return 0;
}

int pthread_condattr_init(pthread_condattr_t *attr)
{
	if(!attr)return EINVAL;

	*attr=(pthread_condattr_t){
		.is_initialized = 1,
		.clock          = CLOCK_REALTIME
	};

	return 0;
}

int pthread_condattr_destroy(pthread_condattr_t *attr)
{
	if(!attr || !attr->is_initialized)return EINVAL;
	attr->is_initialized = 0;
	return 0;
}

int pthread_condattr_setclock(pthread_condattr_t *attr,clockid_t clock)
{
	if(!attr || !attr->is_initialized ||
	   (clock != CLOCK_REALTIME && clock != CLOCK_MONOTONIC))return EINVAL;
	attr->clock = clock;
	return 0;
}

int pthread_condattr_getclock(const pthread_condattr_t *attr,clockid_t *clock)
{
	if(!attr || !attr->is_initialized || !clock)return EINVAL;
	*clock = attr->clock;
	return 0;
}

int pthread_condattr_setpshared(pthread_condattr_t *attr,int shared)
{
	if(!attr || !attr->is_initialized || (shared!=0 && shared!=1))return EINVAL;
	return shared ? ENOTSUP : 0;
}

int pthread_condattr_getpshared(const pthread_condattr_t *attr,int *shared)
{
	if(!attr || !attr->is_initialized || !shared)return EINVAL;
	*shared = 0;
	return 0;
}

int pthread_cond_init(pthread_cond_t *handle,const pthread_condattr_t *attr)
{
	if(!handle || (attr && !attr->is_initialized))return EINVAL;
	if(attr && attr->clock != CLOCK_REALTIME && attr->clock != CLOCK_MONOTONIC)return EINVAL;
#ifdef _POSIX_THREAD_PROCESS_SHARED
	if(attr && attr->process_shared)return ENOTSUP;
#endif
	struct Condition *condition = AllocVec(sizeof(*condition),MEMF_CLEAR);

	if(!condition)return ENOMEM;

	Gate();

	if(condition_id == UINT32_MAX-1)
	{
		Ungate();
		FreeVec(condition);
		return EAGAIN;
	}
	condition->id   =++condition_id;
	condition->clock = attr ? attr->clock : CLOCK_REALTIME;
	condition->next = conditions;
	conditions = condition;
	*handle = condition->id;

	Ungate();

	return 0;
}

int pthread_cond_destroy(pthread_cond_t *handle)
{
	if(!handle)return EINVAL;

	Gate();

	if(*handle == PTHREAD_COND_INITIALIZER)
	{
		*handle = 0;
		Ungate();
		return 0;
	}

	struct Condition **link = FindCondition(*handle),*condition = *link;

	if(!condition)
	{
		Ungate();
		return EINVAL;
	}
	if(condition->refs || condition->waiting)
	{
		Ungate();
		return EBUSY;
	}
	*link = condition->next;
	*handle = 0;

	Ungate();
	FreeVec(condition);

	return 0;
}

/* Called with the registry gate held until the wake finishes using the
 * waiter's stack record. */
static int NotifyOne(struct Condition *condition)
{
	struct Waiter *waiter = condition->head;
	if(!waiter)return 0;
	condition->head = waiter->next;
	if(!condition->head)condition->tail = NULL;
	__atomic_store_n(&waiter->notified,1,__ATOMIC_RELEASE);
	WakeWord(&waiter->notified,1);
	return 1;
}

static int ConditionWait(pthread_cond_t *condition_handle,pthread_mutex_t *mutex_handle,
                         const struct timespec *absolute)
{
	pthread_testcancel();
	int cancellable = GetSysBase()->library.version >= EXEC_TIMED_WAIT_LIBRARY_VERSION &&
	                  SpiceOSNewlibCancellationEnabled();
	volatile uint32_t *interrupt = cancellable ? SpiceOSNewlibCancellationWord() : NULL;
	struct Mutex *mutex;
	int error = ResolveMutex(mutex_handle,&mutex);

	if(error)return error;

	struct Condition *condition;
	error = ResolveCondition(condition_handle,&condition);

	if(error)
	{
		DropMutex(mutex);
		return error;
	}

	Task_t *task = GetCurrentTask();
	struct Waiter waiter = {0};

	Gate();

	if(mutex->owner != task) error=EPERM;
	else if(mutex->depth != 1 || (condition->bound && condition->bound!=mutex))error = EINVAL;
	if(error)
	{	
		Ungate();
		DropCondition(condition);
		DropMutex(mutex);

		return error;
	}

	condition->bound = mutex;
	condition->waiting++;
	mutex->condition_waiters++;

	if(condition->tail) condition->tail->next = &waiter;
	else condition->head = &waiter;

	condition->tail = &waiter;
	mutex->owner = NULL;
	mutex->depth = 0;
	__atomic_store_n(&mutex->held,0,__ATOMIC_RELEASE);

	Ungate();

	WakeWord(&mutex->held,~0u);

	while(!__atomic_load_n(&waiter.notified,__ATOMIC_ACQUIRE))
	{
		if(cancellable && SpiceOSNewlibCancellationPending())break;
		int result;
		if(absolute || cancellable)
		{
			uint64_t deadline = UINT64_MAX;
			if(absolute)
			{
				error = SpiceOSNewlibDeadlineTicks(condition->clock,absolute,&deadline);
				if(error)break;
			}
			if(cancellable && !interrupt)deadline = SpiceOSNewlibCancellationDeadline(deadline);
			result = interrupt ? WaitWordInterruptible(&waiter.notified,0,interrupt,deadline)
			                   : WaitWordUntil(&waiter.notified,0,deadline);
			if(result == EXEC_WAIT_INTERRUPTED)break;
		}
		else result = WaitWord(&waiter.notified,0);
		if(result < 0)
		{	
			error = EINVAL;
			break;
		}
	}
	Gate();
	int canceled = cancellable && SpiceOSNewlibCancellationPending();
	if(error || canceled)
	{

		struct Waiter **link = &condition->head,*previous = NULL;
		while(*link && *link != &waiter)
		{
			previous = *link;
			link = &(*link)->next;
		}
		if(*link)
		{
			*link = waiter.next;
			if(condition->tail == &waiter) condition->tail = previous;
		}
		else if(canceled)NotifyOne(condition);
		else error = 0;
	}
	Ungate();
	int acquired = Acquire(mutex,0,NULL);

	Gate();

	condition->waiting--;
	mutex->condition_waiters--;

	if(!condition->waiting) condition->bound = NULL;

	condition->refs--;
	mutex->refs--;

	Ungate();
	if(canceled)pthread_testcancel();
	return error ? error : acquired;
}

int pthread_cond_wait(pthread_cond_t *condition_handle,pthread_mutex_t *mutex_handle)
{
	return ConditionWait(condition_handle,mutex_handle,NULL);
}

int pthread_cond_timedwait(pthread_cond_t *condition_handle,pthread_mutex_t *mutex_handle,
                           const struct timespec *absolute)
{
	if(!absolute || absolute->tv_nsec < 0 || absolute->tv_nsec >= 1000000000)return EINVAL;
	if(GetSysBase()->library.version < EXEC_TIMED_WAIT_LIBRARY_VERSION)return ENOSYS;
	return ConditionWait(condition_handle,mutex_handle,absolute);
}

static int Notify(pthread_cond_t *handle,int all)
{
	struct Condition *condition;
	int error = ResolveCondition(handle,&condition);

	if(error)return error;

	Gate();

	while(NotifyOne(condition) && all) {}

	Ungate();

	DropCondition(condition);

	return 0;
}

int pthread_cond_signal(pthread_cond_t *handle)
{
	return Notify(handle,0);
}

int pthread_cond_broadcast(pthread_cond_t *handle)
{
	return Notify(handle,1);
}

