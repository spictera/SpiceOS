#ifndef SPICEOS_NEWLIB_EXEC_PTHREAD_INTERNAL_H
#define SPICEOS_NEWLIB_EXEC_PTHREAD_INTERNAL_H

#include <stdint.h>

/* Adapter-private hooks into the existing Exec-backed runtime context. */
void **SpiceOSNewlibThreadValuesSlot(void);
void SpiceOSNewlibThreadValuesCleanup(void **slot);
void SpiceOSNewlibOnceAbandon(void);
int SpiceOSNewlibCancellationEnabled(void);
int SpiceOSNewlibCancellationPending(void);
volatile uint32_t *SpiceOSNewlibCancellationWord(void);
uint64_t SpiceOSNewlibCancellationDeadline(uint64_t deadline);

#endif
