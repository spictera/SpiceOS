/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */

#include <exec/lists.h>
#include <proto/exec.h>
#include <exec/execbase.h>

/* (-276) Insert: Inserts 'node' directly after 'listNode' (if listNode == NULL -> AddHead) */
void ExecInsert(List_t *list, Node_t *node, Node_t *listNode) 
{
	if (listNode == NULL) 
	{
		AddHead(list, node);
		return;
	}

	Node_t *succ = listNode->ln_Succ;

	if (succ == NULL) 
	{
		AddTail(list, node);
		return;
	}

	node->ln_Succ	 = succ;
	node->ln_Pred	 = listNode;
	succ->ln_Pred	 = node;
	listNode->ln_Succ = node;
}

