/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */

#ifndef _LISTS_H
#define _LISTS_H

#include <stddef.h>
#include <stdint.h>

typedef struct Node 
{
	struct Node *ln_Succ; /* Offset 0  (16 bytes på RV64 purecap) */
	struct Node *ln_Pred; /* Offset 16 (16 bytes på RV64 purecap) */
	uint8_t      ln_Type; /* Offset 32 */
	int8_t       ln_Pri;  /* Offset 33 */
	const char  *ln_Name; /* Offset 48 (alignerad till 16 bytes) */
} Node_t; 

typedef struct List 
{
	struct Node *lh_Head;     /* Offset 0  (16 bytes) */
	struct Node *lh_Tail;     /* Offset 16 (16 bytes, alltid NULL) */
	struct Node *lh_TailPred; /* Offset 32 (16 bytes) */
	uint8_t      lh_Type;     /* Offset 48 */
	uint8_t      l_pad;       /* Offset 49 */
} List_t;

#endif
