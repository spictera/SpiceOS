/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */

#include <exec/internal.h>
#include <exec/types.h>
#include <proto/exec.h>
#include <exec/execbase.h>

void ExecPrepareHartTraps(void)
{
	void * __capability context = &CurrentTasks[CurrentHart()]->tc_Context;
	__asm__ volatile("cspecialw mscratchc, %0" :: "C"(context) : "memory");
	__asm__ volatile("cspecialw mtcc, %0" :: "C"(trap_handler));
}

void ExecEnableHartInterrupts(void)
{
	reset_timer();
	__asm__ volatile("csrrs zero, mie, %0" :: "r"(0x888));
	__asm__ volatile("csrrs zero, mstatus, %0" :: "r"(0x8));
}

