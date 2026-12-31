/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */
#ifndef KERNEL_SERVICES_H
#define KERNEL_SERVICES_H

#include "exec/types.h"
#include "exec/ports.h"

void ExecInitHart(unsigned int hart, void (*idle_entry)(void));
void ExecStartSecondaryHarts(void);
void ExecWaitForSmpReady(void);
void ExecPrepareHartTraps(void);
void ExecEnableHartInterrupts(void);
void Schedule(void);
Task_t *ExecCurrentTask(void);
void ExecBlockCurrentTask(void);
void ExecWakeTask(Task_t *task);
void task_exit(void);
void secondary_main(void);
void * __capability CurrentTaskContext(void);
int ExecGetMessageCredentials(const Message_t *message, uint64_t *user_id, uint64_t *group_id, uint64_t *application_id);
int ExecSetTaskCredentials(Task_t *task, uint64_t user_id, uint64_t group_id, uint64_t application_id);

#endif
