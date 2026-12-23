/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */

#include <stddef.h>
#include <exec/task_join.h>
#include <exec/task_park.h>
#include <exec/task_registers.h>
#include <exec/wait_word.h>
#include <exec/priority_select.h>
#include <exec/internal.h>
#include <exec/execbase.h>
#include <exec/lists.h>
#include <kernel_services.h>
#include <devices/virtio.input/input.h>

volatile uint32_t SmpReady;
static uint64_t DispatchTicks[MAX_HARTS];
static ExecTaskPark_t *PendingParks[MAX_HARTS];

enum ParkState { PARK_IDLE, PARK_PENDING, PARK_READY, PARK_READING, PARK_RESUMING };

static int ClaimPark(ExecTaskPark_t *park, uint32_t expected, uint32_t claimed)
{
	return __atomic_compare_exchange_n(&park->state, &expected, claimed, 0,
		__ATOMIC_ACQUIRE, __ATOMIC_RELAXED);
}

int ExecParkCurrentTask(ExecTaskPark_t *park)
{
	if (!park)
		return 0;

	uint64_t interrupts = DisableTimerInterrupts();
	unsigned hart = ExecCurrentHart();
	Task_t *current = CurrentTasks[hart];
	Lock(&queue_locks[hart]);
	int parked = current->tc_State == TASK_RUNNING && ClaimPark(park, PARK_IDLE, PARK_PENDING);
	if (parked) 
	{
		park->task = current;
		PendingParks[hart] = park;
		current->tc_State = TASK_PARKED;
	}
	Unlock(&queue_locks[hart]);

	if (parked)
		__asm__ volatile("ecall" ::: "memory");
	RestoreTimerInterrupts(interrupts);
	return parked;
}

int ExecReadParkedTask(ExecTaskPark_t *park, ExecRegisterSnapshot_t *registers)
{
	if (!park || !registers || !ClaimPark(park, PARK_READY, PARK_READING))
		return 0;

	*registers = park->registers;
	__atomic_store_n(&park->state, PARK_READY, __ATOMIC_RELEASE);
	return 1;
}

int ExecResumeParkedTask(ExecTaskPark_t *park)
{
	if (!park || !ClaimPark(park, PARK_READY, PARK_RESUMING))
		return 0;

	Task_t *task = park->task;
	unsigned hart = task->tc_Hart;
	uint64_t interrupts = DisableTimerInterrupts();
	Lock(&queue_locks[hart]);
	task->tc_State = TASK_READY;
	park->task = NULL;
	__atomic_store_n(&park->state, PARK_IDLE, __ATOMIC_RELEASE);
	Unlock(&queue_locks[hart]);
	RestoreTimerInterrupts(interrupts);
	SignalHart(hart);
	return 1;
}

/* Publish only from the incoming stack after the outgoing context is saved. */
void ExecPublishParkedTask(unsigned hart)
{
	ExecTaskPark_t *park = PendingParks[hart];
	if (park && park->task != CurrentTasks[hart]) 
	{
		PendingParks[hart] = NULL;
		ExecCopySavedTaskRegisters(park->task, &park->registers);
		__atomic_store_n(&park->state, PARK_READY, __ATOMIC_RELEASE);
	}
}

static uint64_t ReadRuntimeTicks(void)
{
	uint64_t ticks;
	__asm__ volatile("rdtime %0":"=r"(ticks));
	return ticks;
}

uint64_t ExecCurrentTaskRuntimeTicks(void)
{
	uint64_t irq = DisableTimerInterrupts();
	uint32_t hart = ExecCurrentHart();
	uint64_t ticks = CurrentTasks[hart]->tc_RuntimeTicks + (ReadRuntimeTicks() - DispatchTicks[hart]);
	RestoreTimerInterrupts(irq);
	return ticks;
}


void task_exit(void)
{
	ExecReleaseAllTaskStorage();
	DisableTimerInterrupts();
	uint32_t hart = ExecCurrentHart();
	Task_t *finished = CurrentTasks[hart];
	Lock(&queue_locks[hart]);
	if (finished->tc_Node.ln_Succ && finished->tc_Node.ln_Pred) 
	{
		ExecRemove(&finished->tc_Node);
	}
	finished->tc_State      = TASK_FINISHED;
	finished->tc_WaitNext   = 0;
	finished->tc_WaitObject = 0;
	Unlock(&queue_locks[hart]);
	__asm__ volatile("ecall" ::: "memory");
	for (;;) 
	{
		__asm__ volatile("wfi");
	}
}

static void ScheduleCore(int ordinary)
{
	uint64_t enables;
	__asm__ volatile("csrr %0,mie":"=r"(enables));

	if(!ordinary && !(enables & 0x88))return; /* IRQ interrupted a kernel critical section. */
	if(ordinary)
	{
		VirtioInputDeferredWake();
		ExecExpireWaitWords();
	}

	uint32_t hart = ExecCurrentHart();
	List_t *queue = &ReadyQueues[hart];
	Task_t *current = CurrentTasks[hart];
	Lock(&queue_locks[hart]);

	if (current != &IdleTasks[hart] && current->tc_State == TASK_RUNNING) 
	{
		current->tc_State = TASK_READY;
	}
	Task_t *next = ExecPickRunnable(queue, current, &IdleTasks[hart]);

	if(next != &IdleTasks[hart]) next->tc_State = TASK_RUNNING;
	if(current->tc_State == TASK_FINISHED) ExecRetiringTasks[hart] = current;
	if (next != current) 
	{
		uint64_t now = ReadRuntimeTicks();
		current->tc_RuntimeTicks += now - DispatchTicks[hart];
		DispatchTicks[hart] = now;
	}
	CurrentTasks[hart] = next;
	Unlock(&queue_locks[hart]);

	/* wait_lock -> queue lock is the wake order; never query while holding
	 * a queue lock. Tasks are hart-pinned, so registration on this hart cannot
	 * race its own scheduler. Remote removals can only leave an early timer. */

	if(!ordinary)
	{
		uint64_t enabled;
		__asm__ volatile("csrr %0,mie":"=r"(enabled));

		if(!(enabled&(1<<7)))reset_timer();
		__asm__ volatile("csrs mie,%0"::"r"(1<<7):"memory");
		return;
	}

	uint64_t deadline,driver_deadline;
	int timed = ExecNextWaitDeadline(hart,&deadline);

	if(VirtioInputDeadline(hart,&driver_deadline) && (!timed||driver_deadline < deadline))
	{
		deadline = driver_deadline;
		timed = 1;
	}
	if(timed) ExecSetWaitTimer(deadline,next == &IdleTasks[hart]);
	if(next == &IdleTasks[hart] && !timed)
		__asm__ volatile("csrc mie, %0"::"r"(1<<7):"memory");
	else
		__asm__ volatile("csrs mie, %0"::"r"(1<<7):"memory");
}

void ExecScheduleIRQ(void)
{
	ScheduleCore(0);
}

void Schedule(void)
{
	uint64_t cause;__asm__ volatile("csrr %0,mcause":"=r"(cause));
	ScheduleCore(!(cause == 11 && VirtioInputWorkerCurrent()));
}

Task_t *ExecCurrentTask(void)
{
	return CurrentTasks[ExecCurrentHart()];
}

void * __capability CurrentTaskContext(void)
{
	return &CurrentTasks[ExecCurrentHart()]->tc_Context;
}

void ExecInitHart(unsigned int hart, void (*idle_entry)(void))
{
	Task_t *idle = &IdleTasks[hart];
	void * __capability sp;
	void * __capability gp;
	void * __capability tp;
	void * __capability pc = (void * __capability)idle_entry;
	__asm__ volatile("cmove %0, csp" : "=C"(sp));
	__asm__ volatile("cmove %0, cgp" : "=C"(gp));
	__asm__ volatile("cmove %0, ctp" : "=C"(tp));
	idle->tc_State = TASK_IDLE;
	idle->tc_Hart = hart;
    idle->tc_PreemptMask=0x88;idle->tc_PlicThreshold=0;
	idle->tc_Context.pc = pc;
	idle->tc_Context.sp = sp;
	idle->tc_Context.gp = gp;
	idle->tc_Context.tp = tp;
	idle->tc_Context.mstatus = 0x1880;
	idle->tc_Context.mepc = __builtin_cheri_address_get(pc);
	DispatchTicks[hart] = ReadRuntimeTicks();
	CurrentTasks[hart] = idle;
	ExecSetTaskCredentials(idle, 0, 0, 0);
}

void ExecStartSecondaryHarts(void)
{
	__asm__ volatile("fence rw, w" ::: "memory");
	SmpReady = 1;
}

void secondary_main(void)
{
	ExecLibrary_t *__capability sysbase = &ExecLibrary;
	__asm__ volatile("cmove cgp, %0" :: "C"(sysbase) : "memory");
	while (!SmpReady) 
	{
		__asm__ volatile("nop");
	}
	__asm__ volatile("fence r, rw" ::: "memory");
	extern void kmain_idle(void);
	ExecInitHart(ExecCurrentHart(), kmain_idle);
	ExecEnableHartInterrupts();
	kmain_idle();
}
