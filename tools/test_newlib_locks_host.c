#include <assert.h>
#include <stdint.h>
#include <pthread.h>
#include <stdlib.h>
#include <stdio.h>
#include <stdatomic.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>
#include "newlib_lock_host_abi.h"
static _Thread_local char identity;
static atomic_uint live;
static unsigned fail_allocate;
void *SpiceOSNewlibLockTask(void){return &identity;}
void *SpiceOSNewlibLockAllocate(size_t n){void *p=fail_allocate?NULL:malloc(n);if(p)atomic_fetch_add(&live,1);return p;}
void SpiceOSNewlibLockFree(void *p){atomic_fetch_sub(&live,1);free(p);}
_Noreturn void SpiceOSNewlibLockFailure(void){abort();}
static pthread_mutex_t wait_gate=PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t wait_cond=PTHREAD_COND_INITIALIZER;
static atomic_uint sleeps;
void SpiceOSNewlibLockWait(volatile uint32_t *word,uint32_t expected)
{
    assert(!pthread_mutex_lock(&wait_gate));
    while(__atomic_load_n(word,__ATOMIC_ACQUIRE)==expected) {
        atomic_fetch_add(&sleeps,1);
        assert(!pthread_cond_wait(&wait_cond,&wait_gate));
    }
    assert(!pthread_mutex_unlock(&wait_gate));
}
void SpiceOSNewlibLockWake(volatile uint32_t *word)
{
    (void)word;
    assert(!pthread_mutex_lock(&wait_gate));
    assert(!pthread_cond_broadcast(&wait_cond));
    assert(!pthread_mutex_unlock(&wait_gate));
}
/* Use a dedicated test word so a single signal wakes a waiter
 * for the right gate, as Exec WakeWord does. */
static void WakeRegistry(uint32_t *word,unsigned count)
{
    (void)word;
    assert(count==1);
    assert(!pthread_mutex_lock(&wait_gate));
    assert(!pthread_cond_signal(&wait_cond));
    assert(!pthread_mutex_unlock(&wait_gate));
}
#define WaitWord SpiceOSNewlibLockWait
#define WakeWord WakeRegistry
#include "../libc/newlib/exec_registry_gate.h"
#undef WaitWord
#undef WakeWord

static uint32_t registry;
static unsigned protected_count;
static void *RegistryWorker(void *unused)
{
    (void)unused;
    for(unsigned i=0;i<2000;i++){
        RegistryEnter(&registry);
        ++protected_count;
        RegistryLeave(&registry);
    }
    return NULL;
}
static void TestRegistry(void)
{
    pthread_t workers[8];
    alarm(20);
    RegistryEnter(&registry);
    for(unsigned i=0;i<8;i++)assert(!pthread_create(&workers[i],NULL,RegistryWorker,NULL));
    while(atomic_load(&sleeps)<8) {}
    RegistryLeave(&registry);
    for(unsigned i=0;i<8;i++)assert(!pthread_join(workers[i],NULL));
    assert(protected_count==16000 && !registry);
    atomic_store(&sleeps,0);
    alarm(0);
    puts("PASS: pthread registry sleeping contention and wake handoff");
}
static _LOCK_T normal,recursive;
static unsigned total;
static atomic_uint ready,go;
static void *Worker(void *unused)
{
    (void)unused;
    assert(!__retarget_lock_try_acquire(normal));
    assert(!__retarget_lock_try_acquire_recursive(recursive));
    atomic_fetch_add(&ready,1);
    while(!atomic_load(&go)) {}
    for(unsigned i=0;i<2000;i++){
        __retarget_lock_acquire(normal);
        unsigned old=total;
        __retarget_lock_acquire_recursive(recursive);
        assert(__retarget_lock_try_acquire_recursive(recursive));
        __retarget_lock_release_recursive(recursive);
        __retarget_lock_release_recursive(recursive);
        total=old+1;
        __retarget_lock_release(normal);
    }
    return NULL;
}
static void Invalid(unsigned mode)
{
    pid_t child=fork();assert(child>=0);
    if(!child){
        if(!freopen("/dev/null","w",stderr))_exit(2);
        if(mode==0)__retarget_lock_release(normal);
        else if(mode==1){__retarget_lock_acquire(normal);__retarget_lock_close(normal);}
        else{fail_allocate=1;_LOCK_T unused;__retarget_lock_init(&unused);}
        _exit(0);
    }
    int status;assert(waitpid(child,&status,0)==child);
    assert(WIFSIGNALED(status)&&WTERMSIG(status)==SIGABRT);
}
int main(void)
{
    TestRegistry();
    __retarget_lock_init(&normal);__retarget_lock_init_recursive(&recursive);
    assert(atomic_load(&live)==2);
    __retarget_lock_acquire(normal);assert(!__retarget_lock_try_acquire(normal));
    __retarget_lock_acquire_recursive(recursive);
    pthread_t workers[8];
    for(unsigned i=0;i<8;i++)assert(!pthread_create(&workers[i],NULL,Worker,NULL));
    while(atomic_load(&ready)!=8) {}
    atomic_store(&go,1);
    while(!atomic_load(&sleeps)) {}
    __retarget_lock_release_recursive(recursive);__retarget_lock_release(normal);
    for(unsigned i=0;i<8;i++)assert(!pthread_join(workers[i],NULL));
    assert(total==16000);
    assert(atomic_load(&sleeps));
    for(unsigned i=0;i<3;i++)Invalid(i);
    __retarget_lock_close(normal);__retarget_lock_close_recursive(recursive);
    assert(!atomic_load(&live));
    puts("PASS: newlib lock ownership, recursive depth, try-lock exclusion, sleeping contention, eight workers and destruction");
}
