/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */

#include <exec/types.h>
#include <exec/execbase.h>

void ExecAddLibrary(void *library)
{
	if (!library || !__builtin_cheri_tag_get(library)) {
		return;
	}
	SetLibrarySuccessor(library, GetSysBase()->LibList);
	GetSysBase()->LibList = library;
}
