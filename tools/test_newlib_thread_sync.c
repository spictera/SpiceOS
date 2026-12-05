#define _GNU_SOURCE
#include <spiceos/exec_time.h>
#include <spiceos/exec_pthread.h>
#include <exec/execbase.h>
#include <proto/exec.h>
#include <errno.h>
#include <stdio.h>
#include <stdint.h>
#define CHECK(c) do{if(!(c)){printf("newlib check failed: pthread sync %s\n",#c);return 0;}}while(0)
static pthread_mutex_t lazy=PTHREAD_MUTEX_INITIALIZER;
static uint32_t start;
static unsigned total,failed;
static void Fail(void){__atomic_store_n(&failed,1,__ATOMIC_RELEASE);}
static void *Contend(void *argument)
{
    while(!__atomic_load_n(&start,__ATOMIC_ACQUIRE))if(WaitWord(&start,0)<0)Fail();
    struct timespec deadline;
    if(clock_gettime(CLOCK_REALTIME,&deadline)){Fail();return NULL;}
    deadline.tv_sec += 30;
    for(unsigned i=0;i<100;i++){
        int error = i%2 ? pthread_mutex_timedlock(&lazy,&deadline) : pthread_mutex_lock(&lazy);
        if(error){Fail();return NULL;}
        total++;
        if(pthread_mutex_trylock(&lazy)!=EBUSY)Fail();
        if(pthread_mutex_unlock(&lazy)){Fail();return NULL;}
    }
    return argument;
}
static pthread_mutex_t mutex=PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t ready_cond=PTHREAD_COND_INITIALIZER,work_cond=PTHREAD_COND_INITIALIZER;
static unsigned ready,tickets,completed;
static void *Consume(void *argument)
{
    if(pthread_mutex_lock(&mutex)){Fail();return NULL;}
    ready++;
    if(pthread_cond_signal(&ready_cond))Fail();
    struct timespec deadline;
    if(clock_gettime(CLOCK_REALTIME,&deadline)){
        Fail();pthread_mutex_unlock(&mutex);return NULL;
    }
    deadline.tv_sec += 30;
    while(!tickets){
        if(pthread_cond_timedwait(&work_cond,&mutex,&deadline)){
            Fail();pthread_mutex_unlock(&mutex);return NULL;
        }
    }
    tickets--;completed++;
    if(pthread_cond_signal(&ready_cond))Fail();
    if(pthread_mutex_unlock(&mutex))Fail();
    return argument;
}
struct ForeignUnlock {pthread_mutex_t *mutex;int result;};
static void *UnlockForeign(void *argument)
{
    struct ForeignUnlock *args=argument;
    args->result=pthread_mutex_unlock(args->mutex);return NULL;
}

static void *TimeOutForeign(void *argument)
{
    pthread_mutex_t *lock = argument;
    struct timespec deadline = {.tv_nsec = 1000000000};
    if(pthread_mutex_timedlock(lock,&deadline)!=EINVAL ||
       clock_gettime(CLOCK_REALTIME,&deadline)){
        Fail();
        return NULL;
    }
    deadline.tv_nsec += 20000000;
    if(deadline.tv_nsec >= 1000000000){
        deadline.tv_nsec -= 1000000000;
        deadline.tv_sec++;
    }
    if(pthread_mutex_timedlock(lock,&deadline)!=ETIMEDOUT){Fail();return NULL;}
    struct timespec now;
    if(clock_gettime(CLOCK_REALTIME,&now) || now.tv_sec < deadline.tv_sec ||
       (now.tv_sec == deadline.tv_sec && now.tv_nsec < deadline.tv_nsec))Fail();
    return NULL;
}

int NewlibThreadSyncSelfTest(void)
{
    pthread_mutexattr_t attr;
    int kind,shared;
    CHECK(!pthread_mutexattr_init(&attr));
    CHECK(!pthread_mutexattr_gettype(&attr,&kind) && kind==PTHREAD_MUTEX_NORMAL);
    CHECK(pthread_mutexattr_settype(&attr,999)==EINVAL);
    CHECK(!pthread_mutexattr_setpshared(&attr,PTHREAD_PROCESS_PRIVATE));
    CHECK(!pthread_mutexattr_getpshared(&attr,&shared) && shared==PTHREAD_PROCESS_PRIVATE);
    CHECK(pthread_mutexattr_setpshared(&attr,PTHREAD_PROCESS_SHARED)==ENOTSUP);
    pthread_mutex_t recursive,errorcheck;
    CHECK(!pthread_mutexattr_settype(&attr,PTHREAD_MUTEX_RECURSIVE));
    CHECK(!pthread_mutex_init(&recursive,&attr));
    CHECK(!pthread_mutex_lock(&recursive) && !pthread_mutex_lock(&recursive));
    const struct timespec expired = {0};
    CHECK(!pthread_mutex_timedlock(&recursive,&expired));
    CHECK(pthread_cond_wait(&work_cond,&recursive)==EINVAL);
    CHECK(pthread_mutex_destroy(&recursive)==EBUSY);
    for(unsigned i=0;i<3;i++)CHECK(!pthread_mutex_unlock(&recursive));
    CHECK(pthread_mutex_unlock(&recursive)==EPERM);
    CHECK(!pthread_mutex_destroy(&recursive));
    CHECK(!pthread_mutexattr_settype(&attr,PTHREAD_MUTEX_ERRORCHECK));
    CHECK(!pthread_mutex_init(&errorcheck,&attr));
    CHECK(!pthread_mutex_lock(&errorcheck));
    CHECK(pthread_mutex_lock(&errorcheck)==EDEADLK);
    CHECK(pthread_mutex_timedlock(&errorcheck,&expired)==EDEADLK);
    CHECK(pthread_mutex_trylock(&errorcheck)==EBUSY);
    struct ForeignUnlock foreign={.mutex=&errorcheck};
    pthread_t task;
    CHECK(!pthread_create(&task,NULL,UnlockForeign,&foreign));
    CHECK(!pthread_join(task,NULL) && foreign.result==EPERM);
    CHECK(!pthread_create(&task,NULL,TimeOutForeign,&errorcheck));
    CHECK(!pthread_join(task,NULL) && !failed);
    CHECK(!pthread_mutex_unlock(&errorcheck));
    CHECK(!pthread_mutex_timedlock(&errorcheck,&expired));
    CHECK(!pthread_mutex_unlock(&errorcheck));
    CHECK(!pthread_mutex_destroy(&errorcheck));
    CHECK(!pthread_mutexattr_destroy(&attr));
    CHECK(pthread_mutexattr_gettype(&attr,&kind)==EINVAL);

    pthread_t workers[4];
    unsigned char data[16]={0};
    void *bounded=__builtin_cheri_bounds_set_exact(data+4,4);
    for(unsigned i=0;i<4;i++)CHECK(!pthread_create(&workers[i],NULL,Contend,bounded));
    __atomic_store_n(&start,1,__ATOMIC_RELEASE);WakeWord(&start,~0u);
    for(unsigned i=0;i<4;i++){
        void *result=NULL;
        CHECK(!pthread_join(workers[i],&result));
        CHECK(__builtin_cheri_equal_exact(result,bounded));
    }
    CHECK(total==400 && !failed);
    pthread_mutex_t stale=lazy;
    CHECK(!pthread_mutex_destroy(&lazy));
    CHECK(pthread_mutex_lock(&lazy)==EINVAL);
    CHECK(!pthread_mutex_init(&lazy,NULL));
    CHECK(pthread_mutex_lock(&stale)==EINVAL);
    CHECK(!pthread_mutex_destroy(&lazy));

    pthread_condattr_t cond_attr;
    CHECK(!pthread_condattr_init(&cond_attr));
    clockid_t clock;
    CHECK(!pthread_condattr_getclock(&cond_attr,&clock) && clock==CLOCK_REALTIME);
    CHECK(pthread_condattr_setclock(&cond_attr,(clockid_t)-1)==EINVAL);
    CHECK(!pthread_condattr_setclock(&cond_attr,CLOCK_MONOTONIC));
    CHECK(!pthread_condattr_getclock(&cond_attr,&clock) && clock==CLOCK_MONOTONIC);
    CHECK(!pthread_condattr_getpshared(&cond_attr,&shared) && shared==PTHREAD_PROCESS_PRIVATE);
    CHECK(!pthread_condattr_setpshared(&cond_attr,PTHREAD_PROCESS_PRIVATE));
    CHECK(pthread_condattr_setpshared(&cond_attr,PTHREAD_PROCESS_SHARED)==ENOTSUP);
    pthread_cond_t empty;
    CHECK(!pthread_cond_init(&empty,&cond_attr));
    CHECK(!pthread_mutex_lock(&mutex));
    struct timespec deadline = {.tv_nsec = 1000000000};
    CHECK(pthread_cond_timedwait(&empty,&mutex,&deadline)==EINVAL);
    CHECK(!clock_gettime(CLOCK_MONOTONIC,&deadline));
    deadline.tv_nsec += 10000000;
    if(deadline.tv_nsec >= 1000000000){
        deadline.tv_nsec -= 1000000000;
        deadline.tv_sec++;
    }
    CHECK(pthread_cond_timedwait(&empty,&mutex,&deadline)==ETIMEDOUT);
    struct timespec now;
    CHECK(!clock_gettime(CLOCK_MONOTONIC,&now));
    CHECK(now.tv_sec > deadline.tv_sec ||
          (now.tv_sec == deadline.tv_sec && now.tv_nsec >= deadline.tv_nsec));
    deadline = (struct timespec){0};
    CHECK(pthread_cond_timedwait(&work_cond,&mutex,&deadline)==ETIMEDOUT);
    CHECK(!pthread_mutex_unlock(&mutex));
    CHECK(!pthread_cond_signal(&empty) && !pthread_cond_broadcast(&empty));
    CHECK(!pthread_cond_destroy(&empty));
    CHECK(pthread_cond_signal(&empty)==EINVAL);
    CHECK(!pthread_condattr_destroy(&cond_attr));
    CHECK(pthread_cond_init(&empty,&cond_attr)==EINVAL);
    CHECK(pthread_cond_wait(&work_cond,&mutex)==EPERM);

    CHECK(!pthread_mutex_lock(&mutex));
    for(unsigned i=0;i<4;i++)CHECK(!pthread_create(&workers[i],NULL,Consume,bounded));
    while(ready!=4)CHECK(!pthread_cond_wait(&ready_cond,&mutex));
    CHECK(!tickets && !completed);
    CHECK(pthread_cond_destroy(&work_cond)==EBUSY);
    CHECK(pthread_mutex_destroy(&mutex)==EBUSY);
    pthread_mutex_t other=PTHREAD_MUTEX_INITIALIZER;
    CHECK(!pthread_mutex_lock(&other));
    CHECK(pthread_cond_wait(&work_cond,&other)==EINVAL);
    CHECK(!pthread_mutex_unlock(&other));
    CHECK(!pthread_mutex_destroy(&other));
    tickets=1;
    CHECK(!pthread_cond_signal(&work_cond));
    while(completed!=1)CHECK(!pthread_cond_wait(&ready_cond,&mutex));
    CHECK(!tickets && pthread_cond_destroy(&work_cond)==EBUSY);
    tickets=3;
    CHECK(!pthread_cond_broadcast(&work_cond));
    /* Selected waiters still need to reacquire this held mutex. */
    CHECK(pthread_cond_destroy(&work_cond)==EBUSY);
    while(completed!=4)CHECK(!pthread_cond_wait(&ready_cond,&mutex));
    CHECK(!tickets);
    CHECK(!pthread_mutex_unlock(&mutex));
    for(unsigned i=0;i<4;i++){
        void *result=NULL;
        CHECK(!pthread_join(workers[i],&result));
        CHECK(__builtin_cheri_equal_exact(result,bounded));
    }
    CHECK(!failed);
    CHECK(!pthread_cond_destroy(&work_cond));
    CHECK(!pthread_cond_destroy(&ready_cond));
    CHECK(!pthread_mutex_destroy(&mutex));
    puts("newlib Exec pthread mutex ownership, contention and condition signal/broadcast passed");
    return 1;
}
