/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */

#include <exec/types.h>

void ExecSumLibrary(Library_t *library) 
{
	if (!library) return;
	
	uint32_t *ptr = (uint32_t *)library;
	size_t words = sizeof(Library_t) / sizeof(uint32_t);
	uint32_t running_sum = 0;
	
	for (size_t i = 2; i < words; i++) 
	{
		if (i != 5) 
		{
			running_sum += ptr[i];
		}
	}
	
	library->sum = running_sum;
}
