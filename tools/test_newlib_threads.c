#define _GNU_SOURCE
#include <spiceos/exec_time.h>
#include <spiceos/exec_pthread.h>
#include <spiceos/exec_context.h>
#include <exec/execbase.h>
#include <exec/wait_word.h>
#include <proto/exec.h>
#include <errno.h>
#include <reent.h>
#include <stdlib.h>
#include <stdio.h>
#include <stdint.h>

#define CHECK(c) do{if(!(c)){printf("newlib check failed: Exec thread %s\n",#c);return 0;}}while(0)
struct Argument {void *value;struct _reent *parent;unsigned explicit_exit;};
static unsigned cleaned,failed,unreachable;
static char cleanup_key;

static void Cleanup(void *argument)
{
	struct Argument *args = argument;
	if(__getreent() == args->parent || errno != 717 || GetTaskStorage(&cleanup_key) != args)
		__atomic_store_n(&failed,1,__ATOMIC_RELEASE);
	void *p = malloc(19);
	if(!p)__atomic_store_n(&failed,1,__ATOMIC_RELEASE);
	free(p);
	__atomic_add_fetch(&cleaned,1,__ATOMIC_RELEASE);
}

static void *Run(void *argument)
{
	struct Argument *args = argument;
	pthread_t self = pthread_self();
	if(!self || !pthread_equal(self,pthread_self()) || __getreent() == args->parent ||
	   pthread_join(self,NULL) != EDEADLK || !SetTaskStorage(&cleanup_key,args,Cleanup))
		__atomic_store_n(&failed,1,__ATOMIC_RELEASE);
	errno = 717;
	if(args->explicit_exit)
	{
		pthread_exit(args->value);
		unreachable = 1;
	}
	return args->value;
}

static uint32_t release_victim,join_attempts;
struct JoinArgument 
{
	pthread_t victim;
	void *result;
	int status;
	uint32_t ready;
};

static void *BlockingRun(void *argument)
{
	while(!__atomic_load_n(&release_victim,__ATOMIC_ACQUIRE))WaitWord(&release_victim,0);
	return Run(argument);
}

static void *JoinRun(void *argument)
{
	struct JoinArgument *args = argument;
	__atomic_add_fetch(&join_attempts,1,__ATOMIC_RELEASE);
	WakeWord(&join_attempts,~0u);
	args->status = pthread_join(args->victim,&args->result);
	return NULL;
}

struct DetachedArgument {
	uint32_t entered,release,cleaning,finish,done;
	unsigned exit_explicitly;
};
static struct DetachedArgument detached_cases[3];

static void Publish(uint32_t *word)
{
	__atomic_store_n(word,1,__ATOMIC_RELEASE);
	WakeWord(word,~0u);
}

static void Await(uint32_t *word)
{
	while(!__atomic_load_n(word,__ATOMIC_ACQUIRE))WaitWord(word,0);
}

static void DetachedCleanup(void *argument)
{
	struct DetachedArgument *args = argument;
	Publish(&args->cleaning);
	Await(&args->finish);
	Publish(&args->done);
}

static void *DetachedRun(void *argument)
{
	struct DetachedArgument *args = argument;
	if(!SetTaskStorage(&cleanup_key,args,DetachedCleanup))
		__atomic_store_n(&failed,1,__ATOMIC_RELEASE);
	Publish(&args->entered);
	Await(&args->release);
	if(args->exit_explicitly)pthread_exit(NULL);
	return NULL;
}

static int TestDetached(pthread_attr_t *attr)
{
	int state;
	CHECK(pthread_detach(0)==ESRCH);
	CHECK(!pthread_attr_getdetachstate(attr,&state) && state==PTHREAD_CREATE_JOINABLE);
	CHECK(pthread_attr_setdetachstate(attr,-1)==EINVAL);

	for(unsigned i=0;i<3;i++)
	{
		struct DetachedArgument *args = &detached_cases[i];
		args->exit_explicitly = i==0;
		CHECK(!pthread_attr_setdetachstate(attr,i==0 ? PTHREAD_CREATE_DETACHED : PTHREAD_CREATE_JOINABLE));
		pthread_t thread;
		CHECK(!pthread_create(&thread,attr,DetachedRun,args));
		Await(&args->entered);
		if(i==1)CHECK(!pthread_detach(thread));
		if(i<2)
		{
			CHECK(pthread_join(thread,NULL)==EINVAL);
			CHECK(pthread_detach(thread)==EINVAL);
		}
		Publish(&args->release);
		Await(&args->cleaning);
		if(i==2)CHECK(!pthread_detach(thread));
		CHECK(pthread_join(thread,NULL)==ESRCH);
		Publish(&args->finish);
		Await(&args->done);
	}
	CHECK(!failed);
	return 1;
}

struct CancelArgument {
	uint32_t ready,requested;
	unsigned order,failed;
};

static void CancelCleanupInner(void *argument)
{
	struct CancelArgument *args = argument;
	if(args->order != 0)args->failed = 1;
	args->order = 1;
}

static void CancelCleanupOuter(void *argument)
{
	struct CancelArgument *args = argument;
	if(args->order != 1)args->failed = 1;
	args->order = 2;
}

static void CancelStorageCleanup(void *argument)
{
	struct CancelArgument *args = argument;
	if(args->order != 2)args->failed = 1;
	args->order = 3;
}

static void *CancelRun(void *argument)
{
	struct CancelArgument *args = argument;
	int previous;
	if(pthread_setcanceltype(PTHREAD_CANCEL_DEFERRED,&previous) ||
	   previous != PTHREAD_CANCEL_DEFERRED ||
	   pthread_setcanceltype(PTHREAD_CANCEL_ASYNCHRONOUS,NULL) != ENOTSUP ||
	   pthread_setcancelstate(PTHREAD_CANCEL_DISABLE,&previous) ||
	   previous != PTHREAD_CANCEL_ENABLE ||
	   !SetTaskStorage(&cleanup_key,args,CancelStorageCleanup))
		args->failed = 1;

	pthread_cleanup_push(CancelCleanupOuter,args);
	pthread_cleanup_push(CancelCleanupInner,args);
	Publish(&args->ready);
	Await(&args->requested);
	pthread_testcancel();
	if(pthread_setcancelstate(PTHREAD_CANCEL_ENABLE,&previous) ||
	   previous != PTHREAD_CANCEL_DISABLE)
		args->failed = 1;
	pthread_testcancel();
	args->failed = 1;
	pthread_cleanup_pop(1);
	pthread_cleanup_pop(1);
	return NULL;
}

static int TestCancellation(void)
{
	struct CancelArgument args = {0};
	pthread_t thread;
	CHECK(pthread_cancel(0)==ESRCH);
	CHECK(!pthread_create(&thread,NULL,CancelRun,&args));
	Await(&args.ready);
	CHECK(!pthread_cancel(thread) && !pthread_cancel(thread));
	Publish(&args.requested);
	void *result = NULL;
	CHECK(!pthread_join(thread,&result));
	CHECK(__builtin_cheri_equal_exact(result,PTHREAD_CANCELED));
	CHECK(args.order==3 && !args.failed);
	CHECK(pthread_cancel(thread)==ESRCH);
	return 1;
}

struct CancelWait {
	pthread_mutex_t mutex;
	pthread_cond_t condition;
	uint32_t ready;
	int timed,cleanup_status;
};

static void UnlockCanceledWait(void *argument)
{
	struct CancelWait *wait = argument;
	wait->cleanup_status = pthread_mutex_unlock(&wait->mutex);
}

static void *CancelConditionRun(void *argument)
{
	struct CancelWait *wait = argument;
	if(pthread_mutex_lock(&wait->mutex))abort();
	pthread_cleanup_push(UnlockCanceledWait,wait);
	Publish(&wait->ready);
	if(wait->timed)
	{
		struct timespec limit;
		if(clock_gettime(CLOCK_REALTIME,&limit))abort();
		limit.tv_sec += 30;
		pthread_cond_timedwait(&wait->condition,&wait->mutex,&limit);
	}
	else pthread_cond_wait(&wait->condition,&wait->mutex);
	pthread_cleanup_pop(1);
	return NULL;
}

static void *JoinTarget(void *argument)
{
	Await(argument);
	return argument;
}

static void *CancelJoinRun(void *argument)
{
	struct JoinArgument *join = argument;
	Publish(&join->ready);
	join->status = pthread_join(join->victim,&join->result);
	return NULL;
}

static int TestBlockingCancellation(void)
{
	for(int timed=0;timed<2;timed++)
	{
		struct CancelWait wait = {
			.mutex = PTHREAD_MUTEX_INITIALIZER,
			.condition = PTHREAD_COND_INITIALIZER,
			.timed = timed,
			.cleanup_status = -1
		};
		pthread_t thread;
		CHECK(!pthread_create(&thread,NULL,CancelConditionRun,&wait));
		Await(&wait.ready);
		CHECK(!pthread_mutex_lock(&wait.mutex));
		CHECK(pthread_cond_destroy(&wait.condition)==EBUSY);
		CHECK(!pthread_cancel(thread));
		CHECK(!pthread_mutex_unlock(&wait.mutex));
		void *result = NULL;
		CHECK(!pthread_join(thread,&result));
		CHECK(__builtin_cheri_equal_exact(result,PTHREAD_CANCELED));
		CHECK(!wait.cleanup_status);
		CHECK(!pthread_cond_destroy(&wait.condition));
		CHECK(!pthread_mutex_destroy(&wait.mutex));
	}

	uint32_t release = 0;
	struct JoinArgument join = {.status = -1};
	pthread_t joiner;
	CHECK(!pthread_create(&join.victim,NULL,JoinTarget,&release));
	CHECK(!pthread_create(&joiner,NULL,CancelJoinRun,&join));
	Await(&join.ready);
	uint64_t ticks;
	__asm__ volatile("rdtime %0":"=r"(ticks));
	CHECK(WaitWordUntil(&release,0,ticks+400000)==EXEC_WAIT_TIMEOUT);
	CHECK(!pthread_cancel(joiner));
	void *result = NULL;
	CHECK(!pthread_join(joiner,&result));
	CHECK(__builtin_cheri_equal_exact(result,PTHREAD_CANCELED));
	CHECK(join.status==-1 && !join.result);
	Publish(&release);
	CHECK(!pthread_join(join.victim,&result));
	CHECK(__builtin_cheri_equal_exact(result,&release));
	return 1;
}

static void *CancelSleepRun(void *argument)
{
	Publish(argument);
	const struct timespec delay = {.tv_sec = 30};
	nanosleep(&delay,NULL);
	return NULL;
}

static int TestSleeps(void)
{
	const struct timespec invalid = {.tv_nsec = 1000000000};
	const struct timespec short_delay = {.tv_nsec = 3000000};
	const struct timespec expired = {0};
	struct timespec remaining = {.tv_sec = 1,.tv_nsec = 2};
	int saved_errno = errno;
	CHECK(nanosleep(&invalid,NULL)==-1 && errno==EINVAL);
	errno = saved_errno;
	CHECK(clock_nanosleep(CLOCK_MONOTONIC,-1,&short_delay,NULL)==EINVAL);
	CHECK(clock_nanosleep((clockid_t)-1,0,&short_delay,NULL)==EINVAL);
	CHECK(!clock_nanosleep(CLOCK_MONOTONIC,TIMER_ABSTIME,&expired,NULL));
	CHECK(errno==saved_errno);

	uint64_t before,after;
	__asm__ volatile("rdtime %0":"=r"(before));
	CHECK(!nanosleep(&short_delay,&remaining));
	__asm__ volatile("rdtime %0":"=r"(after));
	CHECK(after-before>=30000 && remaining.tv_sec==1 && remaining.tv_nsec==2);

	const clockid_t clocks[] = {CLOCK_MONOTONIC,CLOCK_REALTIME};
	for(unsigned i=0;i<sizeof(clocks)/sizeof(clocks[0]);i++)
	{
		struct timespec limit,now;
		CHECK(!clock_gettime(clocks[i],&limit));
		limit.tv_nsec += short_delay.tv_nsec;
		if(limit.tv_nsec>=1000000000){
			limit.tv_nsec -= 1000000000;
			limit.tv_sec++;
		}
		CHECK(!clock_nanosleep(clocks[i],TIMER_ABSTIME,&limit,NULL));
		CHECK(!clock_gettime(clocks[i],&now));
		CHECK(now.tv_sec>limit.tv_sec ||
		      (now.tv_sec==limit.tv_sec && now.tv_nsec>=limit.tv_nsec));
	}

	uint32_t ready = 0;
	pthread_t thread;
	CHECK(!pthread_create(&thread,NULL,CancelSleepRun,&ready));
	Await(&ready);
	CHECK(!nanosleep(&short_delay,NULL));
	CHECK(!pthread_cancel(thread));
	void *result = NULL;
	CHECK(!pthread_join(thread,&result));
	CHECK(__builtin_cheri_equal_exact(result,PTHREAD_CANCELED));
	return 1;
}

extern int NewlibThreadSyncSelfTest(void);
extern int NewlibThreadKeysSelfTest(void);
int NewlibThreadsSelfTest(void)
{
	CHECK(GetSysBase()->library.version>=EXEC_TASK_JOIN_LIBRARY_VERSION);
	pthread_t main_id=pthread_self(),thread;
	CHECK(main_id && pthread_equal(main_id,pthread_self()));
	CHECK(pthread_join(main_id,NULL)==EDEADLK);
	CHECK(pthread_join(0,NULL)==ESRCH);
	const struct timespec expired = {0};
	const struct timespec invalid = {.tv_nsec = 1000000000};
	CHECK(pthread_timedjoin_np(main_id,NULL,&expired)==EDEADLK);
	CHECK(pthread_timedjoin_np(0,NULL,&expired)==ESRCH);
	CHECK(pthread_timedjoin_np(main_id,NULL,&invalid)==EINVAL);
	CHECK(pthread_create(NULL,NULL,Run,NULL)==EINVAL);
	CHECK(pthread_create(&thread,NULL,NULL,NULL)==EINVAL);
	Task_t unused={0};
	CHECK(PrepareTaskJoin(&unused));CHECK(!PrepareTaskJoin(&unused));
	CHECK(!JoinTask(&unused));
	CHECK(!AddTask(&unused,NULL,NULL,0,0));
	CHECK(CancelTaskJoin(&unused));
	CHECK(!CancelTaskJoin(&unused) && !JoinTask(&unused));
	pthread_attr_t attr;
	size_t size;
	CHECK(!pthread_attr_init(&attr));
	CHECK(!pthread_attr_getstacksize(&attr,&size) && size==65536);
	CHECK(pthread_attr_setstacksize(&attr,1)==EINVAL);
	CHECK(!pthread_attr_setstacksize(&attr,131072));
	unsigned char storage[32]={0};
	struct Argument args={
		.value=__builtin_cheri_bounds_set_exact(storage+8,8),
		.parent=__getreent()
	};
	errno=515;
	for(unsigned round=0;round<12;round++)
	{
		args.explicit_exit=round&1;
		CHECK(!pthread_create(&thread,round?NULL:&attr,Run,&args));
		CHECK(thread!=main_id);
		void *result=NULL;
		CHECK(!pthread_join(thread,&result));
		CHECK(__builtin_cheri_equal_exact(result,args.value));
		CHECK(__atomic_load_n(&cleaned,__ATOMIC_ACQUIRE)==round+1);
		CHECK(!__atomic_load_n(&failed,__ATOMIC_ACQUIRE) && !unreachable && errno==515);
		CHECK(pthread_join(thread,NULL)==ESRCH);
	}
	/* A batch of workers spans both harts and keeps distinct task controls alive
	 * until each join. Every argument and cleanup must outlive its worker. */
	pthread_t batch[8];
	args.explicit_exit=0;
	for(unsigned i=0;i<8;i++)CHECK(!pthread_create(&batch[i],NULL,Run,&args));
	for(unsigned i=0;i<8;i++)
	{
		void *result=NULL;
		struct timespec limit;
		CHECK(!clock_gettime(CLOCK_REALTIME,&limit));
		limit.tv_sec += 30;
		CHECK(!pthread_timedjoin_np(batch[i],&result,&limit));
		CHECK(__builtin_cheri_equal_exact(result,args.value));
	}
	CHECK(cleaned==20 && !failed && errno==515);
	pthread_t victim,joiners[2];
	CHECK(!pthread_create(&victim,NULL,BlockingRun,&args));
	void *untouched = storage;
	CHECK(pthread_timedjoin_np(victim,&untouched,&expired)==ETIMEDOUT);
	CHECK(__builtin_cheri_equal_exact(untouched,storage));
	struct timespec limit;
	CHECK(!clock_gettime(CLOCK_REALTIME,&limit));
	limit.tv_nsec += 20000000;
	if(limit.tv_nsec >= 1000000000){
		limit.tv_nsec -= 1000000000;
		limit.tv_sec++;
	}
	CHECK(pthread_timedjoin_np(victim,&untouched,&limit)==ETIMEDOUT);
	CHECK(__builtin_cheri_equal_exact(untouched,storage));
	struct timespec now;
	CHECK(!clock_gettime(CLOCK_REALTIME,&now));
	CHECK(now.tv_sec > limit.tv_sec ||
	      (now.tv_sec == limit.tv_sec && now.tv_nsec >= limit.tv_nsec));
	struct JoinArgument joins[2]={{.victim=victim},{.victim=victim}};
	for(unsigned i=0;i<2;i++)CHECK(!pthread_create(&joiners[i],NULL,JoinRun,&joins[i]));
	for(;;)
	{
		uint32_t observed=__atomic_load_n(&join_attempts,__ATOMIC_ACQUIRE);
		if(observed==2)break;
		CHECK(WaitWord(&join_attempts,observed)>=0);
	}
	__atomic_store_n(&release_victim,1,__ATOMIC_RELEASE);WakeWord(&release_victim,~0u);
	for(unsigned i=0;i<2;i++)CHECK(!pthread_join(joiners[i],NULL));
	CHECK((joins[0].status==0)+(joins[1].status==0)==1);
	for(unsigned i=0;i<2;i++)
	{
		CHECK(joins[i].status==0 || joins[i].status==EINVAL || joins[i].status==ESRCH);
		if(!joins[i].status)CHECK(__builtin_cheri_equal_exact(joins[i].result,args.value));
	}
	CHECK(pthread_join(victim,NULL)==ESRCH);
	CHECK(cleaned==21 && !failed && errno==515);
	CHECK(TestDetached(&attr));
	CHECK(TestCancellation());
	CHECK(TestBlockingCancellation());
	CHECK(TestSleeps());
	CHECK(!pthread_attr_destroy(&attr));
	CHECK(pthread_attr_getstacksize(&attr,&size)==EINVAL);
	CHECK(NewlibThreadSyncSelfTest());
	CHECK(NewlibThreadKeysSelfTest());
	puts("newlib AddTask thread wrappers, join retirement, cleanup and capability results passed");
	return 1;
}
