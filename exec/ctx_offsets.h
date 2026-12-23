/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */

/* Generated from the field order of tc_Context in exec/types.h. 16 bytes per slot. */
#ifndef CTX_OFFSETS_H
#define CTX_OFFSETS_H

#define CTX_PC       0
#define CTX_RA       16
#define CTX_SP       32
#define CTX_GP       48
#define CTX_TP       64
#define CTX_T0       80
#define CTX_T1       96
#define CTX_T2       112
#define CTX_S0       128
#define CTX_S1       144
#define CTX_A0       160
#define CTX_A1       176
#define CTX_A2       192
#define CTX_A3       208
#define CTX_A4       224
#define CTX_A5       240
#define CTX_A6       256
#define CTX_A7       272
#define CTX_S2       288
#define CTX_S3       304
#define CTX_S4       320
#define CTX_S5       336
#define CTX_S6       352
#define CTX_S7       368
#define CTX_S8       384
#define CTX_S9       400
#define CTX_S10      416
#define CTX_S11      432
#define CTX_T3       448
#define CTX_T4       464
#define CTX_T5       480
#define CTX_T6       496
#define CTX_MSTATUS  512
#define CTX_MEPC     520
#define CTX_FP       528
#define CTX_FCSR     784

/* offset of tc_Context inside Task_t: two pointers + priority/state, padded */
#define TASK_CONTEXT_OFFSET 48

#endif
