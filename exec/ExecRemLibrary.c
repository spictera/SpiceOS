/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */

#include <exec/types.h>
#include <exec/execbase.h>

int ExecRemLibrary(Library_t *library)
{
	if (!library || library->open_count > 0) {
		return -1;
	}
	uint64_t removed = __builtin_cheri_address_get(library);
	void *previous = 0;
	for (void *current = GetSysBase()->LibList; current;
		current = LibrarySuccessor(current)) {
		if (__builtin_cheri_address_get(current) == removed) {
			void *next = LibrarySuccessor(current);
			if (previous) {
				SetLibrarySuccessor(previous, next);
			} else {
				GetSysBase()->LibList = next;
			}
			SetLibrarySuccessor(current, 0);
			return 0;
		}
		previous = current;
	}
	return -2;
}
