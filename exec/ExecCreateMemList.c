/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */

#include "memory_internal.h"
ExecMemList_t *ExecCreateMemList(void *memory, size_t bytes, uint32_t attributes, int8_t priority, const char *name)
{
	if (!bytes || bytes % EXEC_MEMORY_PAGE_SIZE || attributes & ~MEM_SELECTOR ||
		MemAddress(memory) % EXEC_MEMORY_PAGE_SIZE || !MemCovers(memory, bytes, EXEC_MEM_DATA_PERMS)) return NULL;
	void *root = MemDerive(memory, MemAddress(memory), bytes);
	if (!root) return NULL;
	char label[32] = {0};
	if (name) 
	{
		for (size_t i = 0; i < sizeof(label) - 1; i++) 
	{
#if defined(__CHERI_PURE_CAPABILITY__)
			if (!MemCovers(name + i, 1, __CHERI_CAP_PERMISSION_PERMIT_LOAD__)) return NULL;
#endif
			label[i] = name[i];
			if (!label[i]) break;
		}
	}
	uint64_t state = ExecMemoryEnter();
	uint64_t base = MemAddress(memory);
	if (!ExecMemoryRoot || base < ExecMemoryBase || base - ExecMemoryBase > ExecMemoryBytes ||
		bytes > ExecMemoryBytes - (base - ExecMemoryBase)) 
	{ 
		ExecMemoryLeave(state); 
		return NULL; 
	}
	ExecMemList_t *result = NULL;
	for (uint32_t i = 0; i < EXEC_MEMORY_MAX_REGIONS; i++) 
	{
		ExecMemList_t *r = &ExecMemoryRegions[i];
		if (r->defined) continue;
		*r = (ExecMemList_t){ 
			.root       = root, 
			.base       = base, 
			.bytes      = bytes,
			.first_page = (base - ExecMemoryBase) / EXEC_MEMORY_PAGE_SIZE,
			.pages      = bytes / EXEC_MEMORY_PAGE_SIZE, .attributes = attributes,
			.priority   = priority, 
			.defined    = 1 
		};
		for (size_t j = 0; j < sizeof(label); j++) r->name[j] = label[j];
		result = MemOpaque(r, sizeof(*r));
		break;
	}
	ExecMemoryLeave(state);
	return result;
}
