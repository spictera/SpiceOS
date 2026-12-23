/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */

#include <exec/lists.h>

void ExecNewList(List_t *list) 
{
	Node_t *head_sentinel = (Node_t *)((char *)list + offsetof(List_t, lh_Head));
	Node_t *tail_sentinel = (Node_t *)((char *)list + offsetof(List_t, lh_Tail));
	
	list->lh_Head     = tail_sentinel;
	list->lh_Tail     = NULL;
	list->lh_TailPred = head_sentinel;
}

