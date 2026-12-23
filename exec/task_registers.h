/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */

#ifndef EXEC_TASK_REGISTERS_H
#define EXEC_TASK_REGISTERS_H

#include <exec/register_snapshot.h>
#include <exec/types.h>
#include <string.h>

/* The caller must keep the trap context stable for the entire copy.
 * PC, RA, GP, TP, and scalar trap metadata are outside the root snapshot. */
static inline void ExecCopySavedTaskRegisters(const Task_t *task, ExecRegisterSnapshot_t *result)
{
	static const struct {
		size_t begin;
		size_t end;
	} runs[] = {
		{ CTX_A0, CTX_S2 },
		{ CTX_S0, CTX_A0 },
		{ CTX_S2, CTX_T3 },
		{ CTX_T0, CTX_S0 },
		{ CTX_T3, CTX_MSTATUS }
	};
	_Static_assert(sizeof(result->general) == CTX_MSTATUS - CTX_T0,
		"snapshot size must cover the trap's general-purpose slots");

	const unsigned char *saved = (const unsigned char *)&task->tc_Context;
	unsigned char *next = (unsigned char *)result->general;
	result->stackPointer = task->tc_Context.sp;
	for (size_t i = 0; i < sizeof(runs) / sizeof(runs[0]); ++i) {
		size_t bytes = runs[i].end - runs[i].begin;
		memcpy(next, saved + runs[i].begin, bytes);
		next += bytes;
	}
}

#endif
