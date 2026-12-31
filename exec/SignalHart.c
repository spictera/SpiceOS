/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */

#include <kernel_services.h>

void SignalHart(uint32_t hart)
{
	volatile uint32_t * __capability msip = 
		(volatile uint32_t * __capability)__builtin_cheri_address_set(
		__builtin_cheri_global_data_get(), CLINT_MSIP + 4 * hart);
	*msip = 1;
}

volatile uint32_t SmpReady;

void ExecStartSecondaryHarts(void)
{
	__atomic_store_n(&SmpReady, 1, __ATOMIC_RELEASE);
	/* Publish scheduler state before the CLINT wakeups. */
	__asm__ volatile("fence w, ow" ::: "memory");
	for (unsigned hart = 1; hart < MAX_HARTS; ++hart)
		SignalHart(hart);
}

void ExecWaitForSmpReady(void)
{
	extern void clear_software_interrupt(void);
	/* boot.S enabled MSIE with global interrupts masked. Acknowledge the
	 * boot or early task IPI before rechecking readiness, so a concurrent
	 * release either becomes visible here or leaves MSIP set for WFI. */
	while (!__atomic_load_n(&SmpReady, __ATOMIC_ACQUIRE)) {
		clear_software_interrupt();
		__asm__ volatile("fence ow, r" ::: "memory");
		if (!__atomic_load_n(&SmpReady, __ATOMIC_ACQUIRE))
			__asm__ volatile("wfi" ::: "memory");
	}
}
