/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */

#include <exec/latency.h>
void RestoreTimerInterrupts(uint64_t token)
{
    unsigned hart;__asm__ volatile("csrr %0,mhartid":"=r"(hart));
    volatile uint32_t *threshold=__builtin_cheri_address_set(__builtin_cheri_global_data_get(),UINT64_C(0x0c200000)+(uint64_t)hart*0x2000);
    *threshold=(uint32_t)(token>>16);
    __asm__ volatile("fence iorw,iorw":::"memory");
    uint64_t enables=token&0x88;
    ExecLatencyRestore(enables);
    if(enables)__asm__ volatile("csrs mie,%0"::"r"(enables):"memory");
}
