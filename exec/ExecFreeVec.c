/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */

#include "memory_internal.h"
int ExecFreeVec(void *p)
{ return ExecMemoryFree(p, 0, MEM_KIND_VEC); }
