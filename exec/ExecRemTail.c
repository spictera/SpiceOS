/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */

#include <exec/lists.h>
#include <exec/types.h>

/* (-264) RemTail: Remoevs and returns last node (NULL if list is empty) */
struct Node *ExecRemTail(List_t *list) 
{
	Node_t *node = list->lh_TailPred;
	Node_t *pred = node->ln_Pred;

	/* Om pred == NULL pekar 'node' på lh_Head, vilket betyder att listan är tom */
	if (pred == NULL) 
	{
		return NULL;
	}

	Node_t *tail_sentinel = (Node_t *)((char *)list + offsetof(List_t, lh_Tail));
	list->lh_TailPred = pred;
	pred->ln_Succ	  = tail_sentinel;

	node->ln_Succ = NULL;
	node->ln_Pred = NULL;
	return node;
}

