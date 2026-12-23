/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */

#include <exec/types.h>
#include <exec/internal.h>

Task_t *CurrentTask(void)
{
	return CurrentTasks[ExecCurrentHart()];
}

