/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */

#include <exec/lists.h>

/* (-246) AddTail: Inserts a node at bottom of list */
void ExecAddTail(List_t *list, Node_t *node) 
{
	Node_t *last = list->lh_TailPred;
	Node_t *tail_sentinel = (Node_t *)((char *)list + offsetof(List_t, lh_Tail));
	
	node->ln_Succ     = tail_sentinel;
	node->ln_Pred     = last;
	last->ln_Succ     = node;
	list->lh_TailPred = node;
}

