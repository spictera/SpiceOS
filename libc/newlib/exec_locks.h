#ifndef SPICEOS_NEWLIB_EXEC_LOCKS_H
#define SPICEOS_NEWLIB_EXEC_LOCKS_H

#include <stddef.h>
#include <stdint.h>

/* Internal layout; applications consume newlib's opaque sys/lock.h ABI. */

struct __lock {
	uint32_t gate;
	uint32_t held;
	void *owner;
	size_t depth;
	unsigned recursive, dynamic;
};

void *SpiceOSNewlibLockTask(void);
void SpiceOSNewlibLockWait(volatile uint32_t *,uint32_t);
void SpiceOSNewlibLockWake(volatile uint32_t *);
void *SpiceOSNewlibLockAllocate(size_t);
void SpiceOSNewlibLockFree(void *);
_Noreturn void SpiceOSNewlibLockFailure(void);

#endif
