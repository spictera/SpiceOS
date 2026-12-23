/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */

#ifndef EXEC_WAIT_WORD_H
#define EXEC_WAIT_WORD_H

#include <stdint.h>

#define EXEC_WAIT_WORD_LIBRARY_VERSION 4u
#define EXEC_TIMED_WAIT_LIBRARY_VERSION 6u
#define EXEC_INTERRUPTIBLE_WAIT_LIBRARY_VERSION 9u
#define EXEC_WAIT_INVALID (-1)
#define EXEC_WAIT_CHANGED 0
#define EXEC_WAIT_WOKEN 1
#define EXEC_WAIT_TIMEOUT 2
#define EXEC_WAIT_INTERRUPTED 3

/* Task context only. Word must remain allocated until every waiter returns.
 * Wait atomically compares/enqueues against WakeWord. The writer must store the
 * new value before waking. Returns -1 for invalid input, 0 for value mismatch,
 * 1 after waiting (possibly spuriously). Always recheck the protected predicate.
 * No cancellation, interrupt use or automatic object lifetime support.
 */

int ExecWaitWord(volatile uint32_t *word, uint32_t expected);
/* Wake at most count waiters on this address; returns the number removed. */
unsigned ExecWakeWord(volatile uint32_t *word, unsigned count);

/* Absolute QEMU virt rdtime ticks (10 MHz). Mismatch wins over an expired
 * deadline. A queued wait returns TIMEOUT only when expiry removes its record;
 * ordinary/unrelated wakes may return WOKEN. Recheck predicates after wakes. */
int ExecWaitWordUntil(volatile uint32_t *word,uint32_t expected,uint64_t deadline);
/* A nonzero interrupt word wins over the primary predicate and deadline.
 * Publish the interrupt word before waking it. UINT64_MAX disables expiry.
 * Both words must remain valid until the wait returns. */
int ExecWaitWordInterruptible(volatile uint32_t *word,uint32_t expected,
                              volatile uint32_t *interrupt,uint64_t deadline);
/* Kernel scheduler hooks. Query only outside scheduler queue locks. */
void ExecExpireWaitWords(void);
int ExecNextWaitDeadline(unsigned hart,uint64_t *deadline);
#endif
