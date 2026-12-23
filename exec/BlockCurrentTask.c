/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */
#include <exec/types.h>
#include <exec/internal.h>
#include <exec/execbase.h>
#include <proto/exec.h>

void BlockCurrentTask(void)
{
	uint32_t hart = CurrentHart();
	Task_t *current = CurrentTasks[hart];
	uint64_t interrupts = DisableTimerInterrupts();
	Lock(&queue_locks[hart]);
	if (current != &IdleTasks[hart] && current->tc_State == TASK_RUNNING) 
	{
		current->tc_State = TASK_WAITING;
	}
	Unlock(&queue_locks[hart]);
	RestoreTimerInterrupts(interrupts);
}

