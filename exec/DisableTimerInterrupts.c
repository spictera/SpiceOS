/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */

#include <exec/types.h>
#include <exec/latency.h>
/* Opaque paired token: old timer/software enables plus old PLIC threshold.
 * Keep MEIE and global MIE untouched so the bounded input top half can run. */
uint64_t DisableTimerInterrupts(void)
{
    uint64_t previous;unsigned hart;
    __asm__ volatile("csrrc %0,mie,%1":"=r"(previous):"r"(UINT64_C(0x88)):"memory");
    __asm__ volatile("csrr %0,mhartid":"=r"(hart));
    volatile uint32_t *threshold=__builtin_cheri_address_set(__builtin_cheri_global_data_get(),UINT64_C(0x0c200000)+(uint64_t)hart*0x2000);
    uint32_t old=*threshold;
    if(old<3)*threshold=3;
    __asm__ volatile("fence iorw,iorw":::"memory");
    ExecLatencyDisable(previous&0x88);
    return (previous&0x88)|((uint64_t)old<<16);
}
