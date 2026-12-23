/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */

#ifndef _TYPES_H
#define _TYPES_H

#pragma once
#include <stdint.h>
#include <stddef.h>
#include <exec/ctx_offsets.h>
#include <exec/smp_config.h>
#include <exec/lists.h>

typedef struct Message Message_t;

typedef enum 
{
	TASK_READY    = 0,
	TASK_RUNNING  = 1,
	TASK_FINISHED = 2,
	TASK_IDLE     = 3,
	TASK_WAITING  = 4,
	TASK_PARKED   = 5
} TaskState_t;

typedef struct Task 
{
	struct Task *tc_Next;
	struct Task *tc_Prev;
	int8_t       tc_Priority;
	uint8_t      tc_State;
	uint8_t      tc_Hart;
	uint8_t      tc_PreemptMask; /* Uses existing padding; Task/context ABI unchanged. */
	uint8_t      tc_PlicThreshold;
	/* Occupies alignment padding before tc_Context, preserving the Task ABI. */
	uint64_t     tc_RuntimeTicks;

	struct 
	{
		void *pc, *ra, *sp, *gp, *tp;
		void *t0, *t1, *t2, *s0, *s1;
		void *a0, *a1, *a2, *a3, *a4, *a5, *a6, *a7;
		void *s2, *s3, *s4, *s5, *s6, *s7, *s8, *s9, *s10, *s11;
		void *t3, *t4, *t5, *t6;
		uint64_t mstatus;
		uint64_t mepc;
		uint64_t fp[32];
		uint64_t fcsr;
	} tc_Context __attribute__((aligned(16)));
	char tc_Name[64];
	char tc_CurrentDirectory[64];
	struct Task *tc_WaitNext;
	void *tc_WaitObject;
	Node_t tc_Node;
} __attribute__((aligned(16))) Task_t;

/* The assembly in trap.S depends on these numbers. Fail the BUILD if they drift. */
_Static_assert(sizeof(void *) == 16, "Task context requires CHERI purecap ABI");
_Static_assert(offsetof(Task_t, tc_Context) == TASK_CONTEXT_OFFSET, "tc_Context offset");
_Static_assert(offsetof(Task_t, tc_Context.pc) - offsetof(Task_t, tc_Context) == CTX_PC, "pc");
_Static_assert(offsetof(Task_t, tc_Context.ra) - offsetof(Task_t, tc_Context) == CTX_RA, "ra");
_Static_assert(offsetof(Task_t, tc_Context.sp) - offsetof(Task_t, tc_Context) == CTX_SP, "sp");
_Static_assert(offsetof(Task_t, tc_Context.a0) - offsetof(Task_t, tc_Context) == CTX_A0, "a0");
_Static_assert(offsetof(Task_t, tc_Context.mstatus) - offsetof(Task_t, tc_Context) == CTX_MSTATUS, "mstatus");
_Static_assert(offsetof(Task_t, tc_Context.fp) - offsetof(Task_t, tc_Context) == CTX_FP, "floating-point registers");
_Static_assert(offsetof(Task_t, tc_Context.fcsr) - offsetof(Task_t, tc_Context) == CTX_FCSR, "floating-point control");
_Static_assert(offsetof(Task_t, tc_Context.mepc) - offsetof(Task_t, tc_Context) == CTX_MEPC, "mepc");

typedef struct Library 
{
	struct Library *next;
	const char     *name;
	uint16_t        version;
	uint16_t        revision;
	uint32_t        open_count;
} Library_t;

#endif
