/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */

#include <exec/types.h>
#include <exec/task_join.h>
#include <exec/internal.h>
#include <exec/execbase.h>
#include <proto/exec.h>

extern ExecLibrary_t *SysBase;

static uint32_t next_hart = 1;

int ExecAddTask(Task_t *task, void (*entry)(void), uint8_t *stack, int stack_size, int8_t priority)
{
	if (!task || !entry || !stack || stack_size <= 0) 
	{
		return 0;
	}

	uint64_t interrupts_were_enabled = DisableTimerInterrupts();
	Lock(&assignment_lock);
	uint32_t hart = next_hart;
	next_hart = (next_hart + 1) % MAX_HARTS;
	Unlock(&assignment_lock);

    RestoreTimerInterrupts(interrupts_were_enabled);
    return ExecAddTaskOnHart(task,entry,stack,stack_size,priority,hart);
}
int ExecAddTaskOnHart(Task_t *task,void (*entry)(void),uint8_t *stack,int stack_size,int8_t priority,unsigned hart)
{
    if(!task||!entry||!stack||stack_size<=0||hart>=MAX_HARTS)return 0;
    uint64_t interrupts_were_enabled=DisableTimerInterrupts();
	Task_t *creator = CurrentTask();
	if (!ExecInheritTaskCredentials(task, creator)) 
	{
		RestoreTimerInterrupts(interrupts_were_enabled);
		return 0;
	}
	if (creator && creator->tc_Hart < MAX_HARTS && creator != &IdleTasks[creator->tc_Hart]) 
	{
		size_t current_directory_length = 0;
		while (current_directory_length <
			sizeof(task->tc_CurrentDirectory) - 1 && 
			creator->tc_CurrentDirectory[current_directory_length]) 
		{
			task->tc_CurrentDirectory[current_directory_length] = creator->tc_CurrentDirectory[current_directory_length];
			current_directory_length++;
		}
		task->tc_CurrentDirectory[current_directory_length] = '\0';
	}
	task->tc_PreemptMask=0x88;task->tc_PlicThreshold=0;
	task->tc_Priority     = priority;
	task->tc_State        = TASK_READY;
	task->tc_Hart         = hart;
	task->tc_RuntimeTicks = 0;
	task->tc_WaitNext     = 0;
	task->tc_WaitObject   = 0;
	arch_init_task_context(task, entry, stack, stack_size);
	task->tc_Context.gp = SysBase;

	ExecTaskJoinStarted(task);
	task->tc_Node.ln_Type = 0;
	task->tc_Node.ln_Pri  = priority;
	task->tc_Node.ln_Name = task->tc_Name;
	Lock(&queue_locks[hart]);
	ExecAddTail(&ReadyQueues[hart], &task->tc_Node);
	Unlock(&queue_locks[hart]);

	RestoreTimerInterrupts(interrupts_were_enabled);
	SignalHart(hart);
	return 1;
}

