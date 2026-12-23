/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */

#include <exec/types.h>
#include <exec/internal.h>
#include <string.h>
#include <exec/execbase.h>
#include <stddef.h>

Task_t *ExecFindTask(char *name)
{
	if(!name) return 0;
	
	// loop all hart
	for(int hart = 0; hart < MAX_HARTS; hart++)
	{
		uint64_t interrupts = DisableTimerInterrupts();
		Lock(&queue_locks[hart]);
		Node_t *node = ReadyQueues[hart].lh_Head;
		while(node && node->ln_Succ)
		{
			Task_t *current = (Task_t *)((char *)node -
				offsetof(Task_t, tc_Node));
			if(!strcmp(name,current->tc_Name))
			{
				Unlock(&queue_locks[hart]);
				RestoreTimerInterrupts(interrupts);
				return current;
			}
			node = node->ln_Succ;
		}
		Unlock(&queue_locks[hart]);
		RestoreTimerInterrupts(interrupts);
	}
	return 0;
}

