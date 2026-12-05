#include <sys/lock.h>
#include <stdint.h>
#include <exec/execbase.h>
#include <exec/internal.h>
#include <proto/exec.h>
extern void uart_puts(const char *);
#define CHECK(c) do {if(!(c)){uart_puts("newlib check failed: lock " #c "\r\n");return 0;}}while(0)
static _LOCK_T normal,recursive;
static unsigned ready,done,total;
static Task_t *contender;
static int Sleeping(Task_t *task)
{
    uint64_t previous=DisableTimerInterrupts();
    Lock(&queue_locks[task->tc_Hart]);
    int result=task->tc_State==TASK_WAITING;
    Unlock(&queue_locks[task->tc_Hart]);
    RestoreTimerInterrupts(previous);return result;
}
extern struct __lock __lock___sfp_recursive_mutex;
static uint64_t Ticks(void){uint64_t n;__asm__ volatile("rdtime %0":"=r"(n));return n;}
int NewlibLocksSelfTest(void)
{
    __retarget_lock_init(&normal);__retarget_lock_init_recursive(&recursive);
    CHECK(normal&&recursive&&__builtin_cheri_tag_get(normal)&&__builtin_cheri_tag_get(recursive));
    __retarget_lock_acquire(normal);CHECK(!__retarget_lock_try_acquire(normal));
    __retarget_lock_release(normal);
    __retarget_lock_acquire_recursive(&__lock___sfp_recursive_mutex);
    CHECK(__retarget_lock_try_acquire_recursive(&__lock___sfp_recursive_mutex));
    __retarget_lock_release_recursive(&__lock___sfp_recursive_mutex);
    __retarget_lock_release_recursive(&__lock___sfp_recursive_mutex);
    return 1;
}
int NewlibLocksWorker(unsigned seed)
{
    CHECK(seed==1||seed==2);
    if(seed==1){
        __retarget_lock_acquire(normal);__retarget_lock_acquire_recursive(recursive);
        __atomic_store_n(&ready,1,__ATOMIC_RELEASE);
        uint64_t until=Ticks()+1200000000ULL;
        while(__atomic_load_n(&ready,__ATOMIC_ACQUIRE)!=2)CHECK(Ticks()<until);
        while(!Sleeping(contender))CHECK(Ticks()<until);
        __retarget_lock_release_recursive(recursive);__retarget_lock_release(normal);
    }else{
        uint64_t until=Ticks()+1200000000ULL;
        while(!__atomic_load_n(&ready,__ATOMIC_ACQUIRE))CHECK(Ticks()<until);
        CHECK(!__retarget_lock_try_acquire(normal));
        CHECK(!__retarget_lock_try_acquire_recursive(recursive));
        contender=CurrentTask();
        __atomic_store_n(&ready,2,__ATOMIC_RELEASE);
        __retarget_lock_acquire(normal);
        __retarget_lock_release(normal);
        uart_puts("newlib contended libc lock sleeps and resumes passed\r\n");
    }
    for(unsigned i=0;i<1000;i++){
        __retarget_lock_acquire(normal);
        unsigned old=total;
        __retarget_lock_acquire_recursive(recursive);
        CHECK(__retarget_lock_try_acquire_recursive(recursive));
        __retarget_lock_release_recursive(recursive);
        __retarget_lock_release_recursive(recursive);
        total=old+1;__retarget_lock_release(normal);
    }
    if(__atomic_add_fetch(&done,1,__ATOMIC_ACQ_REL)==2){
        CHECK(total==2000);
        __retarget_lock_close(normal);__retarget_lock_close_recursive(recursive);
        uart_puts("newlib retargetable locks, recursive ownership and cross-task exclusion passed\r\n");
    }
    return 1;
}
