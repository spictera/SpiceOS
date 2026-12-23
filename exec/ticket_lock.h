/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */

#ifndef EXEC_TICKET_LOCK_H
#define EXEC_TICKET_LOCK_H
#include <stdint.h>
/* A lock word must be initialized to zero before publication. Low half is
 * owner, high half is next ticket. There must be fewer than 65536 waiters. */
#ifndef EXEC_TICKET_SPIN_WAIT
#define EXEC_TICKET_SPIN_WAIT() ((void)0)
#endif
static inline unsigned ExecTicketAcquire(volatile uint32_t *lock)
{
	unsigned ticket = __atomic_fetch_add(lock,UINT32_C(0x10000),__ATOMIC_RELAXED)>>16;
	while((__atomic_load_n(lock,__ATOMIC_ACQUIRE)&65535) != ticket){EXEC_TICKET_SPIN_WAIT();}
	return ticket;
}
static inline void ExecTicketRelease(volatile uint32_t *lock)
{
	uint32_t old=__atomic_load_n(lock,__ATOMIC_RELAXED),next;
	do
	{
		next = (old & UINT32_C(0xffff0000))|((old + 1) & 65535);
	}
	while(!__atomic_compare_exchange_n(lock,&old,next,0,__ATOMIC_RELEASE,__ATOMIC_RELAXED));
}
#endif
