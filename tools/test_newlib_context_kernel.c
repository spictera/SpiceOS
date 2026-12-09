/* Real ordinary newlib wrappers under preemption and automatic task teardown. */
#include <stdlib.h>
#include <errno.h>
#include <string.h>
#include <reent.h>
#include <stdint.h>
#include <exec/execbase.h>
#include <exec/internal.h>
#include <proto/exec.h>
#include "libc/newlib/exec_context.h"
extern void uart_puts(const char *);
#define CHECK(c) do { if (!(c)) { uart_puts("newlib check failed: " #c "\r\n"); return 0; } } while (0)
typedef struct {Task_t *task;struct _reent *context;int *error;unsigned published,cleanups,exiting;} Worker;
static Worker workers[2];
static Task_t observer={.tc_Name="newlib.context.observer"};
static _Alignas(16) uint8_t observer_stack[16384];
static unsigned char key,late_key;
static unsigned manual_cleanup;
static uint64_t Ticks(void){uint64_t now;__asm__ volatile("rdtime %0":"=r"(now));return now;}
static void KeyCleanup(void *value)
{
    if(GetTaskStorage(&key)!=value||ReleaseTaskStorage(&key)) {
        uart_puts("newlib check failed: storage cleanup reentry\r\n");return;
    }
    manual_cleanup++;
}
static void ContextCleanup(struct _reent *context)
{
    unsigned index=(unsigned)(context->_errno-4001);
    if(index>=2||__getreent()!=context||&errno!=&context->_errno) {
        uart_puts("newlib check failed: cleanup context dispatch\r\n");return;
    }
    if(workers[index].exiting&&SetTaskStorage(&late_key,context,NULL)) {
        uart_puts("newlib check failed: storage admitted during task exit\r\n");return;
    }
    void *p=malloc(8);
    if(!p){uart_puts("newlib check failed: allocation in cleanup\r\n");return;}
    free(p);
    __atomic_add_fetch(&workers[index].cleanups,1,__ATOMIC_RELEASE);
}
static int Finished(Task_t *task)
{
    uint64_t previous=DisableTimerInterrupts();
    Lock(&queue_locks[task->tc_Hart]);
    int result=task->tc_State==TASK_FINISHED;
    Unlock(&queue_locks[task->tc_Hart]);
    RestoreTimerInterrupts(previous);return result;
}
static void ObserveCleanup(void)
{
    /* This is a liveness watchdog, not a performance assertion. The host
     * runner independently bounds the complete combined acceptance suite. */
    uint64_t deadline=Ticks()+3000000000ULL;
    for(;;){
        if(__atomic_load_n(&workers[0].published,__ATOMIC_ACQUIRE)&&
           __atomic_load_n(&workers[1].published,__ATOMIC_ACQUIRE)&&
           Finished(workers[0].task)&&Finished(workers[1].task))break;
        if(Ticks()>deadline){uart_puts("newlib check failed: task cleanup timeout\r\n");return;}
    }
    if(__atomic_load_n(&workers[0].cleanups,__ATOMIC_ACQUIRE)!=2||
       __atomic_load_n(&workers[1].cleanups,__ATOMIC_ACQUIRE)!=2) {
        uart_puts("newlib check failed: automatic task cleanup counts\r\n");return;
    }
    uart_puts("newlib task-local malloc, errno, strtok and task-exit cleanup passed\r\n");
}
int NewlibContextSelfTest(void)
{
    CHECK(GetSysBase()->library.version>=EXEC_TASK_STORAGE_LIBRARY_VERSION);
    CHECK(!GetTaskStorage(&key));CHECK(!SetTaskStorage(NULL,&key,NULL));
    CHECK(!SetTaskStorage(&key,NULL,NULL));
    CHECK(SetTaskStorage(&key,&key,KeyCleanup));
    CHECK(!SetTaskStorage(&key,&late_key,NULL));
    CHECK(GetTaskStorage(&key)==&key);
    CHECK(ReleaseTaskStorage(&key)&&manual_cleanup==1);
    CHECK(!GetTaskStorage(&key)&&!ReleaseTaskStorage(&key));
    CHECK(AddTask(&observer,ObserveCleanup,observer_stack,sizeof(observer_stack),0));
    return 1;
}
int NewlibContextWorker(unsigned seed)
{
    CHECK(seed>=1&&seed<=2);unsigned index=seed-1;
    Worker *worker=&workers[index];
    CHECK(SpiceOSNewlibTaskInit());
    struct _reent *first=__getreent();
    CHECK(!errno&&_REENT_RAND_NEXT(first)==1);
    CHECK(!SpiceOSNewlibTaskIsCrashing());
    SpiceOSNewlibMarkTaskCrashing();
    CHECK(SpiceOSNewlibTaskIsCrashing());
    errno=4001+index;first->__cleanup=ContextCleanup;
    first->_cvtbuf=malloc(96);CHECK(first->_cvtbuf);first->_cvtlen=96;
    CHECK(SpiceOSNewlibTaskFini());
    CHECK(__atomic_load_n(&worker->cleanups,__ATOMIC_ACQUIRE)==1);
    CHECK(!SpiceOSNewlibTaskFini());
    /* malloc triggers lazy creation of a fresh, initialized context. */
    void *initial=malloc(32);CHECK(initial);free(initial);
    CHECK(!errno&&_REENT_RAND_NEXT(__getreent())==1);
    CHECK(!SpiceOSNewlibTaskIsCrashing());
    if (!index) SpiceOSNewlibMarkTaskCrashing();
    worker->task=CurrentTask();worker->context=__getreent();worker->error=&errno;
    worker->context->__cleanup=ContextCleanup;
    worker->context->_cvtbuf=malloc(96);CHECK(worker->context->_cvtbuf);
    worker->context->_cvtlen=96;
    char text[]="one,two";CHECK(strtok(text,",")==text);
    errno=4001+index;
    __atomic_store_n(&worker->published,1,__ATOMIC_RELEASE);
    uint64_t deadline=Ticks()+1200000000ULL;
    while(!__atomic_load_n(&workers[1-index].published,__ATOMIC_ACQUIRE))CHECK(Ticks()<deadline);
    CHECK(worker->context!=workers[1-index].context&&worker->error!=workers[1-index].error);
    CHECK(SpiceOSNewlibTaskIsCrashing()==!index);
    CHECK(strtok(NULL,",")==text+4);
    volatile size_t impossible=SIZE_MAX;
    for(unsigned i=0;i<1000;i++){
        errno=4001+index;
        void **p=calloc(2,sizeof(void *));CHECK(p&&!p[0]&&!p[1]);p[0]=worker->context;
        p=realloc(p,512);CHECK(p&&__builtin_cheri_equal_exact(p[0],worker->context));
        CHECK(errno==(int)(4001+index)&&__getreent()==worker->context);
        free(p);
        CHECK(!malloc(impossible)&&errno==ENOMEM);
        errno=4001+index;
    }
    worker->exiting=1;
    uart_puts("newlib ordinary allocation worker passed\r\n");
    return 1;
}
