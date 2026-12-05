#include <exec/internal.h>
#include <exec/execbase.h>
#include <exec/wait_word.h>
#include "libraries/dos_library.h"
extern void uart_puts(const char *);
extern void DOSLockTestAcquire(void);
extern void DOSLockTestRelease(void);
#define CHECK(c) do { if(!(c)){uart_puts("DOS LOCK TEST FAILED: " #c "\r\n");return;} } while(0)
static Task_t low={.tc_Name="dos.lock.owner"},high={.tc_Name="dos.lock.waiter"};
static _Alignas(16) unsigned char stacks[2][16384];
static uint32_t ready,released,finished;
static uint64_t Ticks(void){uint64_t t;__asm__ volatile("rdtime %0":"=r"(t));return t;}
static int Command(int argc,const char *const argv[]){(void)argc;(void)argv;return DOS_OK;}
static void Owner(void)
{
    for(unsigned round=1;round<=32;round++){
        DOSLockTestAcquire();
        __atomic_store_n(&ready,round,__ATOMIC_RELEASE);
        ExecWakeWord(&ready,1);
        /* Let the higher-priority caller try the held lock on this hart. */
        __asm__ volatile("ecall":::"memory");
        __atomic_store_n(&released,round,__ATOMIC_RELEASE);
        DOSLockTestRelease();
        uint64_t deadline=Ticks()+10000000;
        while(__atomic_load_n(&finished,__ATOMIC_ACQUIRE)!=round){
            uint32_t seen=__atomic_load_n(&finished,__ATOMIC_ACQUIRE);
            CHECK(ExecWaitWordUntil(&finished,seen,deadline)>=0 && Ticks()<deadline);
        }
    }
}
static void Waiter(void)
{
    for(unsigned round=1;round<=32;round++){
        uint64_t deadline=Ticks()+10000000;
        while(__atomic_load_n(&ready,__ATOMIC_ACQUIRE)!=round){
            uint32_t seen=__atomic_load_n(&ready,__ATOMIC_ACQUIRE);
            CHECK(ExecWaitWordUntil(&ready,seen,deadline)>=0 && Ticks()<deadline);
        }
        if(round==1)uart_puts("DOS lock: high-priority caller waiting on lower-priority owner\r\n");
        CHECK(DOSLibrary.RegisterCommand("priority-lock-test",Command)==(round==1?DOS_OK:DOS_EEXIST));
        CHECK(__atomic_load_n(&released,__ATOMIC_ACQUIRE)==round);
        __atomic_store_n(&finished,round,__ATOMIC_RELEASE);
        ExecWakeWord(&finished,1);
    }
    uart_puts("DOS lock: 32 same-hart mixed-priority handoffs passed\r\n");
}
int ExecDOSLockSelfTestStart(void)
{
    return ExecAddTaskOnHart(&low,Owner,stacks[0],sizeof(stacks[0]),1,0) &&
           ExecAddTaskOnHart(&high,Waiter,stacks[1],sizeof(stacks[1]),10,0);
}
