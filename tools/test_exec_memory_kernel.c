#include <exec/internal.h>
#include <exec/task_park.h>
#include <exec/task_join.h>
#include <exec/task_registers.h>
#include <exec/wait_word.h>

#include "exec_memory_cases.h"
#ifdef NEWLIB_ABI_SELF_TEST
int NewlibRuntimeSelfTest(void);
int ExecMemorySelfTest(void) { return MemoryApiCases() && NewlibRuntimeSelfTest(); }
#else
int ExecMemorySelfTest(void) { return MemoryApiCases(); }
#endif
static int CapabilityAcrossTimer(void)
{
    void *p=AllocVec(64,MEMF_CLEAR),*after;
    CHECK(p);
    /* Keep a tagged argument in ca0 across several timer interrupts. Do not
     * call C in this interval: ca0 is a caller-saved register in the ABI. */
    __asm__ volatile(
        "cmove ca0, %1\n\t"
        "rdtime t0\n\t"
        "li t2, 3000000\n"
        "1: rdtime t1\n\t"
        "sub t1, t1, t0\n\t"
        "bltu t1, t2, 1b\n\t"
        "cmove %0, ca0"
        : "=C"(after) : "C"(p) : "ca0","t0","t1","t2","memory");
    CHECK(MemTagged(after)&&MemAddress(after)==MemAddress(p)&&
        __builtin_cheri_base_get(after)==__builtin_cheri_base_get(p)&&
        __builtin_cheri_length_get(after)==__builtin_cheri_length_get(p)&&
        __builtin_cheri_perms_get(after)==__builtin_cheri_perms_get(p));
    CHECK(FreeVec(p));
    TEST_NOTE("tagged ca0 survived timer preemption");
    return 1;
}
static int SavedTaskRegisters(void)
{
    void *data = AllocVec(64, MEMF_CLEAR);
    CHECK(data);
    void *local = __builtin_cheri_perms_and(data, ~__CHERI_CAP_PERMISSION_GLOBAL__);
    const Task_t *current = GetCurrentTask();
    ExecRegisterSnapshot_t snapshot;
    void *stack;
    uint64_t interrupts = DisableTimerInterrupts();
    /* ecall saves the actual capability registers and returns to this task.
     * Keep interrupts masked until the saved context has been copied. */
    __asm__ volatile(
        "cmove %0, csp\n\t"
        "cmove ca0, %1\n\t"
        "cmove ca1, %2\n\t"
        "li a2, 42\n\t"
        "ecall"
        : "=&C"(stack) : "C"(data), "C"(local) : "ca0", "ca1", "a2", "memory");
    ExecCopySavedTaskRegisters(current, &snapshot);
    RestoreTimerInterrupts(interrupts);

    CHECK(__builtin_cheri_equal_exact(snapshot.stackPointer, stack));
    CHECK(__builtin_cheri_equal_exact(snapshot.general[0], data));
    CHECK(__builtin_cheri_equal_exact(snapshot.general[1], local));
    CHECK(!MemTagged(snapshot.general[2]) && MemAddress(snapshot.general[2]) == 42);
    CHECK(FreeVec(data));
    TEST_NOTE("Exec saved-task root registers preserve capabilities");
    return 1;
}
static Task_t parkWorker = { .tc_Name = "register park test" };
static _Alignas(16) uint8_t parkStack[65536];
static ExecTaskPark_t park;
static unsigned parkProgress;
static MessagePort_t *parkPort;
static Message_t parkMessages[65];

static void RunParkWorker(void)
{
    for (unsigned round = 0; round < 2; ++round) {
        if (!ExecParkCurrentTask(&park))
            return;
        __atomic_store_n(&parkProgress, round + 1, __ATOMIC_RELEASE);
    }
    while (GetMsg(parkPort)) {
        /* Leave credential lookup to the retirement cleanup path. */
    }
}

static int CooperativePark(void)
{
    ExecRegisterSnapshot_t snapshot, repeated;
    CHECK(!ExecReadParkedTask(&park, &snapshot) && !ExecResumeParkedTask(&park));
    parkPort = CreateMsgPort();
    CHECK(parkPort);
    parkPort->capture_sender_credentials = 1;
    MessagePort_t *exitPort = CreateMsgPort();
    Message_t exitMessage = { .payload = &parkWorker };
    CHECK(exitPort);
    CHECK(!ExecPrepareTaskExitMessage(&parkWorker, parkPort, &exitMessage));
    CHECK(ExecPrepareTaskExitMessage(&parkWorker, exitPort, &exitMessage));
    CHECK(AddTask(&parkWorker, RunParkWorker, parkStack, sizeof(parkStack), 0));
    for (unsigned round = 0; round < 2; ++round) {
        uint64_t started, now;
        __asm__ volatile("rdtime %0" : "=r"(started));
        while (!ExecReadParkedTask(&park, &snapshot)) {
            /* The parked worker deliberately has lower priority. A polling
             * parent must block, rather than yield and immediately win again. */
            static volatile uint32_t park_wait;
            __asm__ volatile("rdtime %0" : "=r"(now));
            ExecWaitWordUntil(&park_wait, 0, now + 10000);
            __asm__ volatile("rdtime %0" : "=r"(now));
            CHECK(now - started < UINT64_C(1200000000));
        }

        CHECK(MemTagged(snapshot.stackPointer));
        CHECK(MemAddress(snapshot.stackPointer) >= MemAddress(parkStack));
        CHECK(MemAddress(snapshot.stackPointer) <= MemAddress(parkStack) + sizeof(parkStack));
        CHECK(__atomic_load_n(&parkProgress, __ATOMIC_ACQUIRE) == round);
        ExecWakeTask(&parkWorker);
        __asm__ volatile("ecall" ::: "memory");
        CHECK(ExecReadParkedTask(&park, &repeated));
        CHECK(__builtin_cheri_equal_exact(snapshot.stackPointer, repeated.stackPointer));
        for (size_t i = 0; i < sizeof(snapshot.general) / sizeof(snapshot.general[0]); ++i)
            CHECK(__builtin_cheri_equal_exact(snapshot.general[i], repeated.general[i]));
        CHECK(__atomic_load_n(&parkProgress, __ATOMIC_ACQUIRE) == round);
        if (round == 1) {
            size_t sent = 0;
            while (sent < sizeof(parkMessages) / sizeof(parkMessages[0]) && PutMsg(parkPort, &parkMessages[sent]))
                ++sent;
            CHECK(sent && sent < sizeof(parkMessages) / sizeof(parkMessages[0]));
            MessagePort_t *ordinary = CreateMsgPort();
            CHECK(ordinary && !ordinary->capture_sender_credentials);
            Message_t message = {0};
            CHECK(PutMsg(ordinary, &message));
            CHECK(WaitPort(ordinary) == ordinary && GetMsg(ordinary) == &message);
            uint64_t user, group, app;
            CHECK(!GetMessageCredentials(&message, &user, &group, &app));
            CHECK(DeleteMsgPort(ordinary));
            TEST_NOTE("Exec ordinary messages bypass the sender credential table");
        }
        CHECK(ExecResumeParkedTask(&park));
    }
    CHECK(WaitPort(exitPort) == exitPort);
    CHECK(GetMsg(exitPort) == &exitMessage && exitMessage.payload == &parkWorker);
    CHECK(parkWorker.tc_State == TASK_FINISHED);
    CHECK(DeleteMsgPort(exitPort));
    TEST_NOTE("Exec task exit delivered through its ordinary message port");
    CHECK(__atomic_load_n(&parkProgress, __ATOMIC_ACQUIRE) == 2);
    Message_t afterExit = {0};
    CHECK(PutMsg(parkPort, &afterExit));
    CHECK(WaitPort(parkPort) == parkPort && GetMsg(parkPort) == &afterExit);
    uint64_t user, group, application;
    CHECK(GetMessageCredentials(&afterExit, &user, &group, &application));
    CHECK(DeleteMsgPort(parkPort));
    TEST_NOTE("Exec retirement reclaims unread message credentials");
    CHECK(!ExecReadParkedTask(&park, &snapshot) && !ExecResumeParkedTask(&park));
    TEST_NOTE("Exec cooperative park and resume preserve a stable snapshot");
    return 1;
}
static int FloatingPointAcrossTimer(void)
{
    uint64_t pattern[32],observed[32],control;
    unsigned hart=CurrentHart();
    for(unsigned i=0;i<32;i++)pattern[i]=0x3ff0000000000000ULL+((uint64_t)(hart+1)<<40)+i;
    uint64_t rounding=hart?0x40:0x60;
    __asm__ volatile(
        "fld f0,0(%1)\n\t"
        "fld f1,8(%1)\n\t"
        "fld f2,16(%1)\n\t"
        "fld f3,24(%1)\n\t"
        "fld f4,32(%1)\n\t"
        "fld f5,40(%1)\n\t"
        "fld f6,48(%1)\n\t"
        "fld f7,56(%1)\n\t"
        "fld f8,64(%1)\n\t"
        "fld f9,72(%1)\n\t"
        "fld f10,80(%1)\n\t"
        "fld f11,88(%1)\n\t"
        "fld f12,96(%1)\n\t"
        "fld f13,104(%1)\n\t"
        "fld f14,112(%1)\n\t"
        "fld f15,120(%1)\n\t"
        "fld f16,128(%1)\n\t"
        "fld f17,136(%1)\n\t"
        "fld f18,144(%1)\n\t"
        "fld f19,152(%1)\n\t"
        "fld f20,160(%1)\n\t"
        "fld f21,168(%1)\n\t"
        "fld f22,176(%1)\n\t"
        "fld f23,184(%1)\n\t"
        "fld f24,192(%1)\n\t"
        "fld f25,200(%1)\n\t"
        "fld f26,208(%1)\n\t"
        "fld f27,216(%1)\n\t"
        "fld f28,224(%1)\n\t"
        "fld f29,232(%1)\n\t"
        "fld f30,240(%1)\n\t"
        "fld f31,248(%1)\n\t"
        "fscsr %3\n\t"
        "rdtime t0\n\tli t2,3000000\n"
        "1: rdtime t1\n\tsub t1,t1,t0\n\tbltu t1,t2,1b\n\t"
        "fsd f0,0(%2)\n\t"
        "fsd f1,8(%2)\n\t"
        "fsd f2,16(%2)\n\t"
        "fsd f3,24(%2)\n\t"
        "fsd f4,32(%2)\n\t"
        "fsd f5,40(%2)\n\t"
        "fsd f6,48(%2)\n\t"
        "fsd f7,56(%2)\n\t"
        "fsd f8,64(%2)\n\t"
        "fsd f9,72(%2)\n\t"
        "fsd f10,80(%2)\n\t"
        "fsd f11,88(%2)\n\t"
        "fsd f12,96(%2)\n\t"
        "fsd f13,104(%2)\n\t"
        "fsd f14,112(%2)\n\t"
        "fsd f15,120(%2)\n\t"
        "fsd f16,128(%2)\n\t"
        "fsd f17,136(%2)\n\t"
        "fsd f18,144(%2)\n\t"
        "fsd f19,152(%2)\n\t"
        "fsd f20,160(%2)\n\t"
        "fsd f21,168(%2)\n\t"
        "fsd f22,176(%2)\n\t"
        "fsd f23,184(%2)\n\t"
        "fsd f24,192(%2)\n\t"
        "fsd f25,200(%2)\n\t"
        "fsd f26,208(%2)\n\t"
        "fsd f27,216(%2)\n\t"
        "fsd f28,224(%2)\n\t"
        "fsd f29,232(%2)\n\t"
        "fsd f30,240(%2)\n\t"
        "fsd f31,248(%2)\n\t"
        "frcsr %0\n\tfscsr zero"
        : "=r"(control): "C"(pattern),"C"(observed),"r"(rounding)
        : "t0","t1","t2","memory","f0","f1","f2","f3","f4","f5","f6","f7","f8","f9","f10","f11","f12","f13","f14","f15","f16","f17","f18","f19","f20","f21","f22","f23","f24","f25","f26","f27","f28","f29","f30","f31");
    for(unsigned i=0;i<32;i++)CHECK(pattern[i]==observed[i]);
    CHECK(control==rounding);
    TEST_NOTE("all floating-point registers and rounding state survived preemption");
    return 1;
}
int ExecMemoryStressTest(void)
{
    int passed=CapabilityAcrossTimer()&&SavedTaskRegisters()&&(CurrentHart()!=0||CooperativePark())&&FloatingPointAcrossTimer()&&MemoryStressCases(CurrentHart() + 1, 1000);
#ifdef NEWLIB_ABI_SELF_TEST
    int NewlibAllocStressTest(unsigned);
    int NewlibContextWorker(unsigned);
    int NewlibLocksWorker(unsigned);
    int NewlibWaitWordWorker(unsigned);
    return passed && NewlibAllocStressTest(CurrentHart() + 1) && NewlibLocksWorker(CurrentHart() + 1) && NewlibWaitWordWorker(CurrentHart() + 1) && NewlibContextWorker(CurrentHart() + 1);
#else
    return passed;
#endif
}
