/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */

#include <exec/types.h>
#include <exec/execbase.h>
#include <string.h>

void *ExecOpenLibrary(const char *name, uint32_t version)
{
	void *lib = GetSysBase()->LibList;

	while (lib) {
		Library_t *header = lib;
		if (strcmp(header->name, name) == 0 && header->version >= version) {
			header->open_count++;
			unsigned int perms = __CHERI_CAP_PERMISSION_PERMIT_LOAD__ |
				__CHERI_CAP_PERMISSION_PERMIT_LOAD_CAPABILITY__;
			return __builtin_cheri_perms_and(lib, perms);
		}
		lib = LibrarySuccessor(lib);
	}
	return 0;
}
