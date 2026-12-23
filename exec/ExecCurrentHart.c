/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */

#include <stddef.h>
#include <stdint.h>

uint32_t ExecCurrentHart(void)
{
	uint32_t hart;
	__asm__ volatile("csrr %0, mhartid" : "=r"(hart));
	return hart;
}

