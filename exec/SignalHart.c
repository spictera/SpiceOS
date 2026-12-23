/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */

#include <exec/types.h>

void SignalHart(uint32_t hart)
{
	volatile uint32_t * __capability msip = 
		(volatile uint32_t * __capability)__builtin_cheri_address_set(
		__builtin_cheri_global_data_get(), CLINT_MSIP + 4 * hart);
	*msip = 1;
}

