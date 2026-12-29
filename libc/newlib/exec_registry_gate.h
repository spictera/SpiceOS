#ifndef SPICEOS_NEWLIB_EXEC_REGISTRY_GATE_H
#define SPICEOS_NEWLIB_EXEC_REGISTRY_GATE_H

#include <stdint.h>

/* Each pthread registry has its own gate. A preempted owner may share
 * our hart, so sleep on contention. These internal waits must not act
 * as cancellation points. WaitWord checks the expected value again
 * before parking, covering an unlock between exchange and wait. */
static inline void RegistryEnter(uint32_t *gate)
{
	uint32_t expected = 0;
	if (__atomic_compare_exchange_n(gate, &expected, 1, 0, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED))
		return;
	/* Acquire as contended so the next release passes on the wakeup. */
	while (__atomic_exchange_n(gate, 2, __ATOMIC_ACQUIRE))
		WaitWord(gate, 2);
}

static inline void RegistryLeave(uint32_t *gate)
{
	if (__atomic_exchange_n(gate, 0, __ATOMIC_RELEASE) == 2)
		WakeWord(gate, 1);
}

#endif
