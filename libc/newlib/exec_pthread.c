#include "exec_time.h"
#include "exec_pthread.h"
#include "exec_context.h"
#include "exec_pthread_internal.h"
#include "exec_locks.h"
#include <errno.h>
#include <setjmp.h>
#include <stdint.h>
#include <reent.h>
#include <exec/execbase.h>
#include <exec/wait_word.h>
#include <proto/exec.h>

#define DEFAULT_STACK 65536
#define MAX_STACK (16*1024*1024)
struct Worker {
	struct Worker *next;
	Task_t task;
	void *stack,*argument,*result;
	void *(*entry)(void *);
	pthread_t id;
	unsigned joining,detached,exiting;
	uint32_t cancel_pending;
	int cancel_state;
	struct _pthread_cleanup_context *cleanup;
	jmp_buf exit_point;
};

static struct Worker *workers;
static uint32_t gate,next_id;
static char worker_key;

static void Gate(void)
{
	while(__atomic_exchange_n(&gate,1,__ATOMIC_ACQUIRE)) {}
}

static void Ungate(void)
{
	__atomic_store_n(&gate,0,__ATOMIC_RELEASE);
}

static pthread_t NewID(void)
{
	pthread_t result = 0;
	Gate();
	if(next_id != UINT32_MAX) result =++next_id;
	Ungate();
	return result; /* IDs never alias a joined/deleted thread. */
}

static struct Worker *Find(pthread_t id)
{
	struct Worker *worker = workers;
	while(worker && worker->id != id) worker = worker->next;
	return worker;
}

static void RemoveWorker(struct Worker *worker)
{
	struct Worker **link = &workers;
	while(*link != worker)link = &(*link)->next;
	*link = worker->next;
}

pthread_t pthread_self(void)
{
	struct Worker *worker = GetTaskStorage(&worker_key);

	if(worker) return worker->id;

	uint32_t *identity = SpiceOSNewlibThreadIdentitySlot();

	if(!*identity) *identity = NewID();
	if(!*identity) SpiceOSNewlibLockFailure();
	return *identity;
}

int pthread_equal(pthread_t a,pthread_t b){return a==b;}

int sched_yield(void)
{
	__asm__ volatile("ecall" ::: "memory");
	return 0;
}

static int ValidAttr(const pthread_attr_t *attr)
{
	return attr && attr->is_initialized && !attr->stackaddr &&
		attr->stacksize>=DEFAULT_STACK && attr->stacksize<=MAX_STACK &&
		!(attr->stacksize&4095) && attr->contentionscope==PTHREAD_SCOPE_SYSTEM &&
		attr->inheritsched==PTHREAD_INHERIT_SCHED && attr->schedpolicy==SCHED_OTHER &&
		!attr->schedparam.sched_priority &&
		(attr->detachstate==PTHREAD_CREATE_JOINABLE || attr->detachstate==PTHREAD_CREATE_DETACHED);
}

int pthread_attr_init(pthread_attr_t *attr)
{
	if(!attr)return EINVAL;
	*attr=(pthread_attr_t){
		.is_initialized  = 1,
		.stacksize       = DEFAULT_STACK,
		.contentionscope = PTHREAD_SCOPE_SYSTEM,
		.inheritsched    = PTHREAD_INHERIT_SCHED,
		.schedpolicy     = SCHED_OTHER,
		.detachstate     = PTHREAD_CREATE_JOINABLE
	};
	return 0;
}

int pthread_attr_destroy(pthread_attr_t *attr)
{
	if(!attr || !attr->is_initialized) return EINVAL;
	attr->is_initialized = 0;
	return 0;
}

int pthread_attr_setstacksize(pthread_attr_t *attr,size_t size)
{
	if(!attr || !attr->is_initialized || size<DEFAULT_STACK || size>MAX_STACK || (size&4095))return EINVAL;
	attr->stacksize = (int)size;
	return 0;
}

int pthread_attr_getstacksize(const pthread_attr_t *attr,size_t *size)
{
	if(!attr || !attr->is_initialized || !size)return EINVAL;
	*size = (size_t)attr->stacksize;
	return 0;
}

int pthread_attr_setdetachstate(pthread_attr_t *attr,int state)
{
	if(!attr || !attr->is_initialized ||
	   (state != PTHREAD_CREATE_JOINABLE && state != PTHREAD_CREATE_DETACHED))return EINVAL;
	attr->detachstate = state;
	return 0;
}

int pthread_attr_getdetachstate(const pthread_attr_t *attr,int *state)
{
	if(!attr || !attr->is_initialized || !state)return EINVAL;
	*state = attr->detachstate;
	return 0;
}

static void DetachWorker(struct Worker *worker)
{
	if(!DetachTask(&worker->task,worker->stack,worker))SpiceOSNewlibLockFailure();
}

static void Run(void)
{
	Task_t *task = GetCurrentTask();
	Gate();
	struct Worker *worker = workers;

	while(worker && &worker->task != task) worker = worker->next;

	Ungate();

	if(!worker || !SpiceOSNewlibTaskInit() || !SetTaskStorage(&worker_key,worker,NULL))
		SpiceOSNewlibLockFailure();
	*SpiceOSNewlibThreadIdentitySlot()=worker->id;
	if(!setjmp(worker->exit_point))
		worker->result = worker->entry(worker->argument);

	Gate();
	worker->exiting = 1;
	unsigned detached = worker->detached;
	if(detached)RemoveWorker(worker);
	Ungate();

	if(detached)DetachWorker(worker);
	/* Exec runs task storage cleanup before the final stack switch. */
}

_Noreturn void pthread_exit(void *result)
{
	struct Worker *worker = GetTaskStorage(&worker_key);

	if(!worker)SpiceOSNewlibLockFailure(); /* Initial application task uses RunMain. */

	worker->result = result;
	worker->cancel_state = PTHREAD_CANCEL_DISABLE;
	while(worker->cleanup)
	{
		struct _pthread_cleanup_context *handler = worker->cleanup;
		worker->cleanup = handler->_previous;
		handler->_routine(handler->_arg);
	}
	SpiceOSNewlibOnceAbandon();
	longjmp(worker->exit_point,1);
}

int pthread_cancel(pthread_t id)
{
	if(GetSysBase()->library.version < EXEC_TASK_JOIN_LIBRARY_VERSION)return ENOSYS;
	Gate();
	struct Worker *worker = Find(id);
	if(!worker || worker->exiting)
	{
		Ungate();
		return ESRCH;
	}
	__atomic_store_n(&worker->cancel_pending,1,__ATOMIC_RELEASE);
	if(GetSysBase()->library.version >= EXEC_INTERRUPTIBLE_WAIT_LIBRARY_VERSION)
		WakeWord(&worker->cancel_pending,~0u);
	Ungate();
	return 0;
}

int pthread_setcancelstate(int state,int *oldstate)
{
	if(state != PTHREAD_CANCEL_ENABLE && state != PTHREAD_CANCEL_DISABLE)return EINVAL;
	struct Worker *worker = GetTaskStorage(&worker_key);
	if(!worker)return ENOTSUP;
	if(oldstate)*oldstate = worker->cancel_state;
	worker->cancel_state = state;
	return 0;
}

int pthread_setcanceltype(int type,int *oldtype)
{
	if(type == PTHREAD_CANCEL_ASYNCHRONOUS)return ENOTSUP;
	if(type != PTHREAD_CANCEL_DEFERRED)return EINVAL;
	if(!GetTaskStorage(&worker_key))return ENOTSUP;
	if(oldtype)*oldtype = PTHREAD_CANCEL_DEFERRED;
	return 0;
}

int SpiceOSNewlibCancellationEnabled(void)
{
	struct Worker *worker = GetTaskStorage(&worker_key);
	return worker && worker->cancel_state == PTHREAD_CANCEL_ENABLE;
}

int SpiceOSNewlibCancellationPending(void)
{
	struct Worker *worker = GetTaskStorage(&worker_key);
	return worker && worker->cancel_state == PTHREAD_CANCEL_ENABLE &&
	       __atomic_load_n(&worker->cancel_pending,__ATOMIC_ACQUIRE);
}

volatile uint32_t *SpiceOSNewlibCancellationWord(void)
{
	if(GetSysBase()->library.version < EXEC_INTERRUPTIBLE_WAIT_LIBRARY_VERSION)return NULL;
	struct Worker *worker = GetTaskStorage(&worker_key);
	return worker && worker->cancel_state == PTHREAD_CANCEL_ENABLE ? &worker->cancel_pending : NULL;
}

uint64_t SpiceOSNewlibCancellationDeadline(uint64_t deadline)
{
	/* Exec waits can only track one address. Bound a cancellable sleep
	 * to 20 ms of the QEMU virt timebase so pending requests get checked. */
	uint64_t now;
	__asm__ volatile("rdtime %0":"=r"(now));
	if(deadline > now && deadline-now > 200000)return now+200000;
	return deadline;
}

void pthread_testcancel(void)
{
	if(SpiceOSNewlibCancellationPending())pthread_exit(PTHREAD_CANCELED);
}

void _pthread_cleanup_push(struct _pthread_cleanup_context *handler,
                          void (*routine)(void *),void *argument)
{
	struct Worker *worker = GetTaskStorage(&worker_key);
	handler->_routine = routine;
	handler->_arg = argument;
	handler->_previous = worker ? worker->cleanup : NULL;
	if(worker)worker->cleanup = handler;
}

void _pthread_cleanup_pop(struct _pthread_cleanup_context *handler,int execute)
{
	struct Worker *worker = GetTaskStorage(&worker_key);
	if(worker)worker->cleanup = handler->_previous;
	if(execute)handler->_routine(handler->_arg);
}

int pthread_create(pthread_t *id,const pthread_attr_t *attributes,void *(*entry)(void *),void *argument)
{
	if(!id || !entry) return EINVAL;
	if(GetSysBase()->library.version<EXEC_TASK_JOIN_LIBRARY_VERSION) return ENOSYS;

	pthread_attr_t defaults;

	if(!attributes)
	{
		pthread_attr_init(&defaults);
		attributes=&defaults;
	}
	if(!ValidAttr(attributes)) return ENOTSUP;
	if(attributes->detachstate == PTHREAD_CREATE_DETACHED &&
	   GetSysBase()->library.version < EXEC_DETACH_LIBRARY_VERSION)return ENOSYS;

	struct Worker *worker = AllocVec(sizeof(*worker),MEMF_CLEAR);

	if(!worker) return EAGAIN;

	worker->stack    = AllocVec((size_t)attributes->stacksize,MEMF_ANY);
	worker->id       = NewID();
	worker->entry    = entry;
	worker->argument = argument;
	worker->detached = attributes->detachstate == PTHREAD_CREATE_DETACHED;
	worker->cancel_state = PTHREAD_CANCEL_ENABLE;

	if(!worker->stack || !worker->id || !PrepareTaskJoin(&worker->task))
	{
		if(worker->stack)FreeVec(worker->stack);
		FreeVec(worker);
		return EAGAIN;
	}

	worker->task.tc_Name[0] = 'p';
	worker->task.tc_Name[1] = 't';

	Gate();

	worker->next = workers;
	workers = worker;

	Ungate();

	pthread_t created_id=worker->id;

	if(!AddTask(&worker->task,Run,worker->stack,attributes->stacksize,GetCurrentTask()->tc_Priority))
	{
		Gate();
		RemoveWorker(worker);
		Ungate();

		if(!CancelTaskJoin(&worker->task))
			SpiceOSNewlibLockFailure();

		FreeVec(worker->stack);
		FreeVec(worker);

		return EAGAIN;
	}
	*id = created_id;
	return 0;
}

static int JoinWorker(struct Worker *worker,const struct timespec *absolute)
{
	int cancellable = GetSysBase()->library.version >= EXEC_TIMED_JOIN_LIBRARY_VERSION &&
	                  SpiceOSNewlibCancellationEnabled();
	if(!absolute && !cancellable)return JoinTask(&worker->task) ? 0 : EINVAL;
	volatile uint32_t *interrupt = cancellable ? SpiceOSNewlibCancellationWord() : NULL;

	int first = 1;
	for(;;)
	{
		if(cancellable && SpiceOSNewlibCancellationPending())return ECANCELED;
		uint64_t deadline = UINT64_MAX;
		int error = 0;
		if(absolute)
		{
			deadline = 0;
			error = SpiceOSNewlibDeadlineTicks(CLOCK_REALTIME,absolute,&deadline);
			if(error && (error != ETIMEDOUT || !first))return error;
		}
		if(cancellable && !interrupt)deadline = SpiceOSNewlibCancellationDeadline(deadline);
		int joined = interrupt ? JoinTaskInterruptible(&worker->task,interrupt,deadline)
		                       : JoinTaskUntil(&worker->task,deadline);
		if(joined == EXEC_JOIN_RETIRED)return 0;
		if(joined == EXEC_JOIN_INTERRUPTED)return ECANCELED;
		if(joined != EXEC_JOIN_TIMEOUT)return EINVAL;
		if(error == ETIMEDOUT)return error;
		first = 0;
	}
}

static int JoinThread(pthread_t id,void **result,const struct timespec *absolute)
{
	if(GetSysBase()->library.version<EXEC_TASK_JOIN_LIBRARY_VERSION) return ENOSYS;
	if(id==pthread_self()) return EDEADLK;
	pthread_testcancel();

	Gate();

	struct Worker *worker = Find(id);

	if(!worker)
	{
		Ungate();
		return ESRCH;
	}
	if(worker->joining || worker->detached)
	{
		Ungate();
		return EINVAL;
	}

	worker->joining = 1;

	Ungate();

	int error = JoinWorker(worker,absolute);
	if(error)
	{
		Gate();
		worker->joining = 0;
		Ungate();

		if(error == ECANCELED)pthread_testcancel();
		return error;
	}

	if(result) *result = worker->result;

	Gate();
	RemoveWorker(worker);
	Ungate();

	if(!FreeVec(worker->stack) || !FreeVec(worker))
		SpiceOSNewlibLockFailure();

	return 0;
}

int pthread_join(pthread_t id,void **result)
{
	return JoinThread(id,result,NULL);
}

int pthread_timedjoin_np(pthread_t id,void **result,const struct timespec *absolute)
{
	if(!absolute || absolute->tv_nsec < 0 || absolute->tv_nsec >= 1000000000)return EINVAL;
	if(GetSysBase()->library.version < EXEC_TIMED_JOIN_LIBRARY_VERSION)return ENOSYS;
	return JoinThread(id,result,absolute);
}

int pthread_detach(pthread_t id)
{
	if(GetSysBase()->library.version < EXEC_DETACH_LIBRARY_VERSION)return ENOSYS;
	Gate();
	struct Worker *worker = Find(id);
	if(!worker)
	{
		Ungate();
		return ESRCH;
	}
	if(worker->joining || worker->detached)
	{
		Ungate();
		return EINVAL;
	}

	worker->detached = 1;
	unsigned exiting = worker->exiting;
	if(exiting)RemoveWorker(worker);
	Ungate();

	if(exiting)DetachWorker(worker);
	return 0;
}
