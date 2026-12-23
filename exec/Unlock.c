/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */

#include <exec/types.h>
#include <exec/ticket_lock.h>
extern void ExecLatencyLockReleased(volatile uint32_t *);
void Unlock(volatile uint32_t *lock)
{
    ExecLatencyLockReleased(lock);ExecTicketRelease(lock);
}
