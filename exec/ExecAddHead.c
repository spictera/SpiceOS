/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */

#include <exec/lists.h>

/* (-240) AddHead: Inserts a node in top of list */
void ExecAddHead(List_t *list, Node_t *node) 
{
	struct Node *first = list->lh_Head;
	struct Node *head_sentinel = (Node_t *)((char *)list + offsetof(List_t, lh_Head));
	
	node->ln_Succ  = first;
	node->ln_Pred  = head_sentinel;
	first->ln_Pred = node;
	list->lh_Head  = node;
}

