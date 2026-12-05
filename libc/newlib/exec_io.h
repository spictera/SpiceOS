#ifndef SASOS_NEWLIB_EXEC_IO_H
#define SASOS_NEWLIB_EXEC_IO_H

void **SasosNewlibResourceSlot(void);
void SasosNewlibIOCleanup(void *);
void SasosNewlibDiagnostic(const char *);

#endif
