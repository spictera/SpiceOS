/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */

#include <exec/lists.h>

/* (-258) RemHead: Removes and returns first node (NULL if list is empty) */
struct Node *ExecRemHead(List_t *list) 
{
	Node_t *node = list->lh_Head;
	Node_t *succ = node->ln_Succ;

	/* If succ == NULL point 'node' at lh_Tail, which means the list is empty */
	if (succ == NULL) 
	{
		return NULL;
	}

	Node_t *head_sentinel = (Node_t *)((char *)list + offsetof(List_t, lh_Head));
	list->lh_Head = succ;
	succ->ln_Pred = head_sentinel;

	node->ln_Succ = NULL;
	node->ln_Pred = NULL;
	return node;
}

