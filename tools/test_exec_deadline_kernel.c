#include <exec/internal.h>
#include <exec/execbase.h>
#include <proto/exec.h>
extern void uart_puts(const char *);
#define CHECK(c) do{if(!(c)){uart_puts("DEADLINE TEST FAILED: " #c "\r\n");return;}}while(0)
static Task_t tasks[2]={{.tc_Name="deadline.waiter"},{.tc_Name="deadline.observer"}};
static _Alignas(16) unsigned char stacks[2][16384];
static uint32_t word,started,finished;
static uint64_t waiter_deadline;
static uint32_t release_detached;
static Task_t interrupt_task={.tc_Name="deadline.interrupt"};
static _Alignas(16) unsigned char interrupt_stack[16384];
static uint32_t interrupt_word,interrupt_finished;
static uint64_t Ticks(void){uint64_t n;__asm__ volatile("rdtime %0":"=r"(n));return n;}
static unsigned storageKey, storageCleanups;
static void StorageCleanup(void *value)
{
    CHECK(GetTaskStorage(&storageKey)==value);
    CHECK(!ReleaseTaskStorage(&storageKey));
    ++storageCleanups;
}
static void Waiter(void)
{
    CHECK(SetTaskStorage(&storageKey,&tasks[0],StorageCleanup));
    CHECK(GetTaskStorage(&storageKey)==&tasks[0]);
    uint64_t deadline=Ticks()+20000000; /* two seconds, with no device tasks */
    waiter_deadline=deadline;
    __atomic_store_n(&started,1,__ATOMIC_RELEASE);
    CHECK(WaitWordUntil(&word,0,deadline)==EXEC_WAIT_TIMEOUT);
    CHECK(Ticks()>=deadline && !word);
    CHECK(GetTaskStorage(&storageKey)==&tasks[0]);
    CHECK(ReleaseTaskStorage(&storageKey) && storageCleanups==1);
    CHECK(!GetTaskStorage(&storageKey));
    CHECK(SetTaskStorage(&storageKey,&word,NULL));
    CHECK(GetTaskStorage(&storageKey)==&word);
    CHECK(ReleaseTaskStorage(&storageKey) && !GetTaskStorage(&storageKey));
    __atomic_store_n(&finished,1,__ATOMIC_RELEASE);WakeWord(&finished,~0u);
    uart_puts("Exec deadline: idle waiter resumed after deadline\r\n");
}
static int HartIdle(unsigned hart)
{
    uint64_t previous=DisableTimerInterrupts();Lock(&queue_locks[hart]);
    int idle=CurrentTasks[hart]==&IdleTasks[hart];
    Unlock(&queue_locks[hart]);RestoreTimerInterrupts(previous);return idle;
}
static void DetachedWorker(void)
{
    while(!__atomic_load_n(&release_detached,__ATOMIC_ACQUIRE))
        CHECK(WaitWord(&release_detached,0)>=0);
}

static void CheckDetachedReclamation(void)
{
    size_t before=AvailMem(MEMF_ANY);
    Task_t *task=AllocVec(sizeof(*task),MEMF_CLEAR);
    unsigned char *stack=AllocVec(16384,MEMF_ANY);
    CHECK(task && stack && PrepareTaskJoin(task));
    CHECK(AddTask(task,DetachedWorker,stack,16384,0));
    CHECK(DetachTask(task,stack,task));
    CHECK(JoinTaskUntil(task,0)==EXEC_JOIN_INVALID);
    CHECK(AvailMem(MEMF_ANY)<before);
    __atomic_store_n(&release_detached,1,__ATOMIC_RELEASE);
    WakeWord(&release_detached,1);

    uint64_t watchdog=Ticks()+10000000;
    while(AvailMem(MEMF_ANY)!=before){
        CHECK(Ticks()<watchdog);
        CHECK(WaitWordUntil(&word,0,Ticks()+10000)==EXEC_WAIT_TIMEOUT);
    }
    uart_puts("Exec detach: stack and task allocations reclaimed after retirement\r\n");
}

static void InterruptWaiter(void)
{
    CHECK(WaitWordUntil(&word,0,Ticks()+20000000)==EXEC_WAIT_WOKEN);
    CHECK(WaitWordInterruptible(&word,0,&interrupt_word,UINT64_MAX)==EXEC_WAIT_INTERRUPTED);
    CHECK(!word);
    __atomic_store_n(&interrupt_finished,1,__ATOMIC_RELEASE);
    WakeWord(&interrupt_finished,1);
}

static void CheckInterruptibleWait(void)
{
    uint32_t pending=1;
    CHECK(WaitWordInterruptible(&word,1,&pending,0)==EXEC_WAIT_INTERRUPTED);
    CHECK(WaitWordInterruptible(&word,0,NULL,0)==EXEC_WAIT_INVALID);
    CHECK(AddTask(&interrupt_task,InterruptWaiter,interrupt_stack,sizeof(interrupt_stack),0));
    uint64_t watchdog=Ticks()+10000000;
    for(unsigned phase=0;phase<2;phase++){
        unsigned hart=interrupt_task.tc_Hart;
        for(;;){
            uint64_t previous=DisableTimerInterrupts();
            Lock(&queue_locks[hart]);
            int parked=interrupt_task.tc_State==TASK_WAITING;
            Unlock(&queue_locks[hart]);RestoreTimerInterrupts(previous);
            if(parked)break;
            CHECK(Ticks()<watchdog);
            CHECK(WaitWordUntil(&word,0,Ticks()+10000)==EXEC_WAIT_TIMEOUT);
        }
        uint64_t next;
        if(!phase){
            CHECK(ExecNextWaitDeadline(hart,&next) && next>Ticks());
            CHECK(WakeWord(&word,1)==1);
        }
        CHECK(!ExecNextWaitDeadline(hart,&next));
    }
    __atomic_store_n(&interrupt_word,1,__ATOMIC_RELEASE);
    CHECK(WakeWord(&interrupt_word,1)==1);
    while(!__atomic_load_n(&interrupt_finished,__ATOMIC_ACQUIRE))
        CHECK(WaitWordUntil(&interrupt_finished,0,watchdog)!=EXEC_WAIT_TIMEOUT);
    CHECK(!WakeWord(&word,1) && !WakeWord(&interrupt_word,1));
    uart_puts("Exec interruptible wait: secondary wake and record cleanup passed\r\n");
}

static void Observer(void)
{
    uint64_t watchdog=Ticks()+10000000;
    while(!__atomic_load_n(&started,__ATOMIC_ACQUIRE))CHECK(Ticks()<watchdog);
    while(!HartIdle(tasks[0].tc_Hart))CHECK(Ticks()<watchdog);
    CHECK(!GetTaskStorage(&storageKey));
    CHECK(SetTaskStorage(&storageKey,&tasks[1],NULL));
    CHECK(GetTaskStorage(&storageKey)==&tasks[1]);
    CHECK(ReleaseTaskStorage(&storageKey) && !GetTaskStorage(&storageKey));
    uint64_t next;
    CHECK(ExecNextWaitDeadline(tasks[0].tc_Hart,&next) && next==waiter_deadline);
    CHECK(WaitWordUntil(&word,1,0)==EXEC_WAIT_CHANGED);
    CHECK(WaitWordUntil(&word,0,0)==EXEC_WAIT_TIMEOUT);
    CHECK(WaitWordUntil(NULL,0,UINT64_MAX)==EXEC_WAIT_INVALID);
    uint64_t deadline=Ticks()+250000; /* both harts now have only blocked tasks */
    CHECK(WaitWordUntil(&word,0,deadline)==EXEC_WAIT_TIMEOUT);
    CHECK(Ticks()>=deadline);
    /* Stop our hart's periodic timer too: only the other hart's retained
     * deadline can produce the wake that completes this untimed wait. */
    while(!__atomic_load_n(&finished,__ATOMIC_ACQUIRE))CHECK(WaitWord(&finished,0)>=0);
    CHECK(!ExecNextWaitDeadline(tasks[0].tc_Hart,&next));
    CHECK(!WakeWord(&word,~0u)); /* all expired stack records were removed */
    uart_puts("Exec deadline: both-idle timeout and record cleanup passed\r\n");
    CheckDetachedReclamation();
    CheckInterruptibleWait();
}
int ExecDeadlineSelfTestStart(void)
{
    return AddTask(&tasks[0],Waiter,stacks[0],sizeof(stacks[0]),0) &&
        AddTask(&tasks[1],Observer,stacks[1],sizeof(stacks[1]),0);
}
