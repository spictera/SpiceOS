/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */

#include <exec/types.h>
#include <exec/execbase.h>

void ExecCloseLibrary(Library_t *library)
{
	if (!library) {
		return;
	}
	uint64_t closed = __builtin_cheri_address_get(library);
	for (void *lib = GetSysBase()->LibList; lib; lib = LibrarySuccessor(lib)) {
		if (__builtin_cheri_address_get(lib) != closed) {
			continue;
		}
		Library_t *header = lib;
		if (header->open_count > 0) {
			header->open_count--;
		}
		return;
	}
}
