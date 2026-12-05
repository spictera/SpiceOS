/* Native scheduler tests: prove a contender sleeps, then exercise wake races. */
#include <exec/internal.h>
#include <exec/execbase.h>
#include <proto/exec.h>
extern void uart_puts(const char *);
#define CHECK(c) do { if(!(c)){uart_puts("newlib check failed: wait word " #c "\r\n");return 0;} } while(0)
static uint32_t word=7,other_word,ready,ack;
static Task_t *contender;
static uint64_t Ticks(void){uint64_t n;__asm__ volatile("rdtime %0":"=r"(n));return n;}
static int Sleeping(Task_t *task)
{
    uint64_t previous=DisableTimerInterrupts();
    Lock(&queue_locks[task->tc_Hart]);
    int sleeping=task->tc_State==TASK_WAITING;
    Unlock(&queue_locks[task->tc_Hart]);
    RestoreTimerInterrupts(previous);
    return sleeping;
}
int NewlibWaitWordSelfTest(void)
{
    CHECK(GetSysBase()->library.version>=EXEC_WAIT_WORD_LIBRARY_VERSION);
    CHECK(WaitWord(NULL,0)==-1);
    CHECK(WakeWord(&other_word,1)==0);
    CHECK(WakeWord(NULL,1)==0);
    volatile uint32_t *short_cap=__builtin_cheri_bounds_set_exact(&word,2);
    CHECK(WaitWord(short_cap,7)==-1 && WakeWord(short_cap,1)==0);
    volatile uint32_t *unaligned=(volatile uint32_t *)((unsigned char *)&word+1);
    CHECK(WaitWord(unaligned,7)==-1 && WakeWord(unaligned,1)==0);
    return 1;
}
int NewlibWaitWordWorker(unsigned seed)
{
    CHECK(seed==1||seed==2);
    if(seed==2){
        contender=CurrentTask();
        __atomic_store_n(&ready,1,__ATOMIC_RELEASE);
        while(__atomic_load_n(&word,__ATOMIC_ACQUIRE)==7) CHECK(WaitWord(&word,7)>=0);
        CHECK(__atomic_load_n(&word,__ATOMIC_ACQUIRE)==8);
        __atomic_store_n(&ack,1,__ATOMIC_RELEASE);
    }else{
        CHECK(WaitWord(&word,6)==0);
        uint64_t deadline=Ticks()+1200000000ULL;
        while(!__atomic_load_n(&ready,__ATOMIC_ACQUIRE)) CHECK(Ticks()<deadline);
        while(!Sleeping(contender)) CHECK(Ticks()<deadline);
        CHECK(WakeWord(&other_word,~0u)==0);
        CHECK(WakeWord(&word,0)==0);
        volatile uint32_t *short_cap=__builtin_cheri_bounds_set_exact(&word,2);
        CHECK(WakeWord(short_cap,1)==0);
        __atomic_store_n(&word,8,__ATOMIC_RELEASE);
        /* A differently bounded capability to the same address is the same key. */
        volatile uint32_t *bounded=__builtin_cheri_bounds_set_exact(&word,sizeof(word));
        CHECK(WakeWord(bounded,1)==1);
        CHECK(WakeWord(&word,~0u)==0);
        while(!__atomic_load_n(&ack,__ATOMIC_ACQUIRE)) CHECK(Ticks()<deadline);
        CHECK(WaitWord(&word,7)==0);
        __atomic_store_n(&ready,2,__ATOMIC_RELEASE);
    }
    uint64_t start_deadline=Ticks()+1200000000ULL;
    while(__atomic_load_n(&ready,__ATOMIC_ACQUIRE)!=2) CHECK(Ticks()<start_deadline);
    /* Two-way handoff includes wake-before-enqueue and enqueue-before-wake.
     * The host watchdog bounds deadlocks; no polling loop replaces blocking. */
    for(unsigned round=0;round<200;round++){
        uint32_t expected=8+round*2+(seed==1?0:1);
        for(;;){
            uint32_t observed=__atomic_load_n(&word,__ATOMIC_ACQUIRE);
            if(observed==expected) break;
            CHECK(WaitWord(&word,observed)>=0);
        }
        __atomic_store_n(&word,expected+1,__ATOMIC_RELEASE);
        WakeWord(&word,~0u);
    }
    if(seed==2)uart_puts("newlib scheduler wait-word sleeping, bounded wake and race handoffs passed\r\n");
    return 1;
}
