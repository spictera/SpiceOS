/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */

#include <exec/types.h>
#include <exec/lists.h>

/* (-252) Remove: Tar bort en specifik nod från listan */
void ExecRemove(Node_t *node) 
{
	Node_t *succ = node->ln_Succ;
	Node_t *pred = node->ln_Pred;
	
	pred->ln_Succ = succ;
	succ->ln_Pred = pred;
	
	node->ln_Succ = NULL;
	node->ln_Pred = NULL;
}

