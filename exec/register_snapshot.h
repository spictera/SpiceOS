/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */

#ifndef EXEC_REGISTER_SNAPSHOT_H
#define EXEC_REGISTER_SNAPSHOT_H

/* Root candidates in saved capability slots, in a0–a7, s0–s11, t0–t6 order. */
typedef struct ExecRegisterSnapshot {
	void *stackPointer;
	void *general[27];
} ExecRegisterSnapshot_t;

#endif
