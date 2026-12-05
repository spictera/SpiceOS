#ifndef SASOS_NEWLIB_EXEC_LOCKS_H
#define SASOS_NEWLIB_EXEC_LOCKS_H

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

void *SasosNewlibLockTask(void);
void SasosNewlibLockWait(volatile uint32_t *,uint32_t);
void SasosNewlibLockWake(volatile uint32_t *);
void *SasosNewlibLockAllocate(size_t);
void SasosNewlibLockFree(void *);
_Noreturn void SasosNewlibLockFailure(void);

#endif
