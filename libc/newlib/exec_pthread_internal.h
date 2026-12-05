#ifndef SASOS_NEWLIB_EXEC_PTHREAD_INTERNAL_H
#define SASOS_NEWLIB_EXEC_PTHREAD_INTERNAL_H

#include <stdint.h>

/* Adapter-private hooks into the existing Exec-backed runtime context. */
void **SasosNewlibThreadValuesSlot(void);
void SasosNewlibThreadValuesCleanup(void **slot);
void SasosNewlibOnceAbandon(void);
int SasosNewlibCancellationEnabled(void);
int SasosNewlibCancellationPending(void);
volatile uint32_t *SasosNewlibCancellationWord(void);
uint64_t SasosNewlibCancellationDeadline(uint64_t deadline);

#endif
