/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */

#include "memory_internal.h"
void *ExecAllocMem(size_t bytes, uint32_t flags)
{ return ExecMemoryAllocate(bytes, flags, MEM_KIND_MEM); }
