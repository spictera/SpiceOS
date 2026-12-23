/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */

#include <exec/task_park.h>
#include <exec/task_join.h>
#include <exec/internal.h>
#include <exec/execbase.h>
#include <exec/wait_word.h>

struct JoinRecord {
	struct JoinRecord *next;
    Message_t reap_message;
	Task_t *task,*creator;
	void *stack,*allocation;
	MessagePort_t *exit_port;
	Message_t *exit_message;
	unsigned started,joining;
	uint32_t retired;
};

static struct JoinRecord *records;
static volatile uint32_t join_lock;
Task_t *ExecRetiringTasks[MAX_HARTS];

static uint64_t Enter(void)
{
	uint64_t state = DisableTimerInterrupts();
	Lock(&join_lock);
	return state;
}

static void Leave(uint64_t state)
{
	Unlock(&join_lock);
	RestoreTimerInterrupts(state);
}

static struct JoinRecord **Find(Task_t *task)
{
	struct JoinRecord **link = &records;
	while(*link && (*link)->task != task) link = &(*link)->next;
	return link;
}

static int PrepareCompletion(Task_t *task, MessagePort_t *port, Message_t *message)
{
	if(!task || task == CurrentTask() || task->tc_Node.ln_Succ || task->tc_Node.ln_Pred) return 0;

	struct JoinRecord *record = ExecAllocVec(sizeof(*record),MEMF_CLEAR);

	if(!record) return 0;

	record->task    = task;
	record->creator = CurrentTask();
	record->exit_port = port;
	record->exit_message = message;
	uint64_t state = Enter();

	if(*Find(task))
	{
		Leave(state);
		ExecFreeVec(record);
		return 0;
	}

	record->next = records;
	records = record;
	Leave(state);

	return 1;
}

int ExecPrepareTaskJoin(Task_t *task)
{
	return PrepareCompletion(task, NULL, NULL);
}

int ExecPrepareTaskExitMessage(Task_t *task, MessagePort_t *port, Message_t *message)
{
	if (!IsMessagePort(port) || !message)
		return 0;

	uint64_t interrupts = DisableTimerInterrupts();
	Lock(&port->lock);
	Lock(&message_state_lock);
	int valid = port->active && !port->capture_sender_credentials && !message->queued;
	Unlock(&message_state_lock);
	Unlock(&port->lock);
	RestoreTimerInterrupts(interrupts);
	return valid && PrepareCompletion(task, port, message);
}

int ExecCancelTaskJoin(Task_t *task)
{
	uint64_t state = Enter();
	struct JoinRecord **link = Find(task),*record = *link;

	if(!record || record->started || record->creator != CurrentTask())
	{
		Leave(state);
		return 0;
	}

	*link = record->next;
	Leave(state);
	ExecFreeVec(record);

	return 1;
}

void ExecTaskJoinStarted(Task_t *task)
{
	uint64_t state = Enter();
	struct JoinRecord *record = *Find(task);

	if(record)record->started = 1;

	Leave(state);
}

static int Join(Task_t *task,volatile uint32_t *interrupt,int timed,uint64_t deadline)
{
	if(!task || task == CurrentTask()) return EXEC_JOIN_INVALID;

	uint64_t state = Enter();
	struct JoinRecord *record = *Find(task);

	if(!record || !record->started || record->joining || record->allocation || record->exit_message)
	{
		Leave(state);
		return EXEC_JOIN_INVALID;
	}

	record->joining = 1;
	Leave(state);
	int waited = EXEC_WAIT_CHANGED;
	if(interrupt)
	{
		do {
			waited = ExecWaitWordInterruptible(&record->retired,0,interrupt,deadline);
		} while(waited == EXEC_WAIT_WOKEN);
	}
	else while(!__atomic_load_n(&record->retired,__ATOMIC_ACQUIRE))
	{
		waited = timed ? ExecWaitWordUntil(&record->retired,0,deadline)
		               : ExecWaitWord(&record->retired,0);
		if(waited == EXEC_WAIT_TIMEOUT || waited == EXEC_WAIT_INVALID)break;
	}
	state = Enter();
	if(interrupt && (waited == EXEC_WAIT_INTERRUPTED || waited == EXEC_WAIT_INVALID))
	{
		record->joining = 0;
		Leave(state);
		return waited == EXEC_WAIT_INTERRUPTED ? EXEC_JOIN_INTERRUPTED : EXEC_JOIN_INVALID;
	}
	if(!record->retired)
	{
		record->joining = 0;
		Leave(state);
		return waited == EXEC_WAIT_TIMEOUT ? EXEC_JOIN_TIMEOUT : EXEC_JOIN_INVALID;
	}
	struct JoinRecord **link = Find(task);
	*link = record->next;
	Leave(state);
	ExecFreeVec(record);

	return EXEC_JOIN_RETIRED;
}

int ExecJoinTask(Task_t *task)
{
	return Join(task,NULL,0,0);
}

int ExecJoinTaskUntil(Task_t *task,uint64_t deadline)
{
	return Join(task,NULL,1,deadline);
}

int ExecJoinTaskInterruptible(Task_t *task,volatile uint32_t *interrupt,uint64_t deadline)
{
	if(!interrupt)return EXEC_JOIN_INVALID;
	return Join(task,interrupt,1,deadline);
}

static void ReclaimDetached(struct JoinRecord *record)
{
	ExecFreeVec(record->stack);
	ExecFreeVec(record->allocation);
	ExecFreeVec(record);
}

static MessagePort_t *reaper_port;
static Task_t reaper_task={.tc_Name="exec.reaper"};
static _Alignas(4096) uint8_t reaper_stack[16384];
static void Reaper(void)
{
    for(;;){
        Message_t *message=ExecGetMsg(reaper_port);
        if(!message){ExecWaitPort(reaper_port);continue;}
        struct JoinRecord *record=(struct JoinRecord *)((char *)message - offsetof(struct JoinRecord,reap_message));
        ReclaimDetached(record);
    }
}
int ExecStartTaskReaper(void)
{
    reaper_port=ExecCreateMsgPort();
    if(!reaper_port)return 0;
    return ExecAddTaskOnHart(&reaper_task,Reaper,reaper_stack,sizeof(reaper_stack),1,MAX_HARTS-1);
}

int ExecDetachTask(Task_t *task,void *stack,void *allocation)
{
	if(!task || !stack || !allocation || stack == allocation)return 0;

	uint64_t state = Enter();
	struct JoinRecord **link = Find(task),*record = *link;
	if(!record || !record->started || record->joining || record->allocation || record->exit_message)
	{
		Leave(state);
		return 0;
	}
	record->stack = stack;
	record->allocation = allocation;
	int retired = record->retired;
	if(retired)*link = record->next;
	Leave(state);

	if(retired)ReclaimDetached(record);
	return 1;
}

/* Called by trap.S after loading the incoming stack and replacing mscratchc.
 * Nothing in the outgoing task or its stack is accessed after publication.
 * Keep join_lock across WakeWord so the joiner cannot free the record while
 * the wake implementation is still using its address. */
void ExecRetireSwitchedTask(void)
{
	unsigned hart = ExecCurrentHart();
	ExecPublishParkedTask(hart);
	Task_t *task = ExecRetiringTasks[hart];

	if(!task) return;

	ExecRetiringTasks[hart] = NULL;
	ExecReleaseTaskCredentials(task);
	uint64_t state = Enter();
	struct JoinRecord **link = Find(task),*record = *link;

	if(record)
	{
		if (record->exit_message) {
			MessagePort_t *port = record->exit_port;
			Message_t *message = record->exit_message;
			*link = record->next;
			Leave(state);
			ExecFreeVec(record);
			ExecPutMsg(port, message);
			return;
		}
		if(record->allocation)
		{
			*link = record->next;
			Leave(state);
			ExecPutMsg(reaper_port,&record->reap_message);
			return;
		}
		__atomic_store_n(&record->retired,1,__ATOMIC_RELEASE);
		ExecWakeWord(&record->retired,~0u);
	}
	Leave(state);
}
