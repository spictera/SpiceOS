/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */

#ifndef SMP_CONFIG_H
#define SMP_CONFIG_H

#ifndef MAX_HARTS
#define MAX_HARTS        2
#endif
#define HART_STACK_SIZE  16384
#define CLINT_MSIP       0x2000000
#define PLIC_MCLAIM_BASE 0x0C200004ULL 
#define MAX_IO_REQ       16

#define SENTRY(func) __builtin_cheri_seal_entry((void*)func)

#endif
