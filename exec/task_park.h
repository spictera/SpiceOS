/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */

#ifndef EXEC_TASK_PARK_H
#define EXEC_TASK_PARK_H

#include <exec/register_snapshot.h>
#include <exec/types.h>

/* Zero-initialize before use. The controller keeps this record alive through
 * resume and finishes any reads of the parked stack before resuming. The
 * target enters at a point with no locks held. */
typedef struct ExecTaskPark {
	uint32_t state;
	Task_t *task;
	ExecRegisterSnapshot_t registers;
} ExecTaskPark_t;

int ExecParkCurrentTask(ExecTaskPark_t *park);
int ExecReadParkedTask(ExecTaskPark_t *park, ExecRegisterSnapshot_t *registers);
int ExecResumeParkedTask(ExecTaskPark_t *park);

/* Called from the existing post-switch hook on the incoming stack. */
void ExecPublishParkedTask(unsigned hart);

#endif
