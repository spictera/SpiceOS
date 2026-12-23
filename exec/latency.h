/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */

#ifndef EXEC_LATENCY_H
#define EXEC_LATENCY_H

#include <stdint.h>
#include <exec/smp_config.h>

#define EXEC_LOCK_PROFILES 128u

/* rdtime is the shared 10 MHz platform timebase, not per-hart rdcycle. */
typedef struct __attribute__((aligned(64))) {
	uint64_t irq_start,irq_max,irq_count,trap_max,trap_start,preempt_start,preempt_max;
	unsigned irq_active,preempt_active;
} ExecHartLatency;

typedef struct __attribute__((aligned(64))) {
	uint64_t acquired,wait_max,hold_max,acquisitions,owner_task;
} ExecLockLatency;

extern ExecHartLatency ExecLatencyHarts[MAX_HARTS];
extern uint64_t ExecLatencyLockKeys[EXEC_LOCK_PROFILES];
extern ExecLockLatency ExecLatencyLocks[MAX_HARTS][EXEC_LOCK_PROFILES];
void ExecLatencyDisable(uint64_t previous);
void ExecLatencyRestore(uint64_t previous);
void ExecLatencyTrapEnter(void);
void ExecLatencyTrapReturn(uint64_t status);

#endif
