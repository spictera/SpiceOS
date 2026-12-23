/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */

#include "memory_internal.h"
int ExecFreeMem(void *p, size_t bytes)
{ return ExecMemoryFree(p, bytes, MEM_KIND_MEM); }
