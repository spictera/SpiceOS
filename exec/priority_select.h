/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */

#ifndef EXEC_PRIORITY_SELECT_H
#define EXEC_PRIORITY_SELECT_H
#include <stddef.h>
#ifndef EXEC_PRIORITY_HOST_TEST
#include <exec/types.h>
#endif
/* Start after current to retain round-robin fairness within a priority. */
static inline Task_t *ExecPickRunnable(List_t *queue,Task_t *current,Task_t *idle)
{
	Node_t *start=current == idle ? queue->lh_Head : current->tc_Node.ln_Succ;

	if(!start||!start->ln_Succ) start = queue->lh_Head;
	if(!start||!start->ln_Succ) return idle;

	Node_t *node = start;
	Task_t *best = idle;
	do
	{
		Task_t *candidate = (Task_t *)((char *)node - offsetof(Task_t,tc_Node));
		if((candidate->tc_State == TASK_READY||candidate->tc_State == TASK_RUNNING) &&
			(best == idle||candidate->tc_Priority>best->tc_Priority)) 
			best = candidate;

		node = node->ln_Succ;

		if(!node->ln_Succ) node = queue->lh_Head;
	} while(node !=start);
	return best;
}
#endif
