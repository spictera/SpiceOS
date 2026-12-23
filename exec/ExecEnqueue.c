/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */

#include <exec/types.h>
#include <exec/lists.h>

/* (-270) Enqueue: Inserts a node sorted after ln_Pri */
void ExecEnqueue(List_t *list, Node_t *node) 
{
	int8_t pri = node->ln_Pri;
	Node_t *curr = list->lh_Head;

	/* loop all nodes til we find a node with lower priority */
	while (curr->ln_Succ != NULL && curr->ln_Pri >= pri) 
	{
		curr = curr->ln_Succ;
	}

	Node_t *pred = curr->ln_Pred;
	node->ln_Succ = curr;
	node->ln_Pred = pred;
	pred->ln_Succ = node;
	curr->ln_Pred = node;
}


