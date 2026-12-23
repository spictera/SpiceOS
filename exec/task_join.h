/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */

#ifndef EXEC_TASK_JOIN_H
#define EXEC_TASK_JOIN_H

#include <exec/types.h>
#include <exec/ports.h>

#define EXEC_TASK_JOIN_LIBRARY_VERSION 5u
#define EXEC_TIMED_JOIN_LIBRARY_VERSION 7u
#define EXEC_DETACH_LIBRARY_VERSION 8u
#define EXEC_JOIN_INVALID 0
#define EXEC_JOIN_RETIRED 1
#define EXEC_JOIN_TIMEOUT 2
#define EXEC_JOIN_INTERRUPTED 3

/* Opt-in join bookkeeping around AddTask; Task_t and existing AddTask ABI stay
 * unchanged. Prepare before AddTask, cancel only when AddTask fails. Join has
 * one consumer and returns after storage cleanup and the final stack switch.
 * Caller owns Task_t/stack and must retain both until join succeeds. */
int ExecStartTaskReaper(void);
int ExecPrepareTaskJoin(Task_t *task);
int ExecCancelTaskJoin(Task_t *task);
int ExecJoinTask(Task_t *task);
/* Absolute QEMU virt timebase ticks. Timeout leaves the task joinable. */
int ExecJoinTaskUntil(Task_t *task,uint64_t deadline);
/* Same deadline and interrupt word semantics as ExecWaitWordInterruptible.
 * Interruption releases the claim and leaves the task joinable. */
int ExecJoinTaskInterruptible(Task_t *task,volatile uint32_t *interrupt,uint64_t deadline);
/* Transfer ownership of two distinct AllocVec allocations after AddTask.
 * The task control must be resident in allocation. On success, Exec frees
 * stack and allocation after final retirement. Caller must stop using both. */
int ExecDetachTask(Task_t *task,void *stack,void *allocation);
/* Internal Exec-style completion. Register before AddTask and retain the
 * ordinary port, message, task and stack until the message is received.
 * The caller reserves the message and uses ExecCancelTaskJoin if AddTask fails. */
int ExecPrepareTaskExitMessage(Task_t *task, MessagePort_t *port, Message_t *message);
/* Kernel scheduler hooks, not application APIs. */
void ExecTaskJoinStarted(Task_t *task);
void ExecRetireSwitchedTask(void);
extern Task_t *ExecRetiringTasks[MAX_HARTS];

#endif
