/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */

#include "memory_internal.h"
#include <exec/internal.h>
#include <exec/execbase.h>
static volatile uint32_t memory_lock;
extern char _heap_start[], _heap_end[];
uint64_t ExecMemoryEnter(void)
{
	uint64_t state = DisableTimerInterrupts();
	Lock(&memory_lock);
	return state;
}
void ExecMemoryLeave(uint64_t state)
{
	Unlock(&memory_lock);
	RestoreTimerInterrupts(state);
}
uint64_t ExecMemoryClassEnter(ExecMemList_t *list, uint32_t class_index)
{
	uint64_t state = DisableTimerInterrupts();
	Lock(&list->class_locks[class_index]);
	return state;
}
void ExecMemoryClassLeave(ExecMemList_t *list, uint32_t class_index, uint64_t state)
{
	Unlock(&list->class_locks[class_index]);
	RestoreTimerInterrupts(state);
}
int InitExecMemory(void)
{
	uint64_t start = MemAddress(_heap_start), end = MemAddress(_heap_end);
	if (end <= start) return 0;
	void *root = __builtin_cheri_address_set(__builtin_cheri_global_data_get(), start);
	root = __builtin_cheri_bounds_set_exact(root, end - start);
	return ExecMemoryInit(root, end - start);
}
