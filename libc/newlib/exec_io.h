#ifndef SPICEOS_NEWLIB_EXEC_IO_H
#define SPICEOS_NEWLIB_EXEC_IO_H

void **SpiceOSNewlibResourceSlot(void);
void SpiceOSNewlibIOCleanup(void *);
void SpiceOSNewlibDiagnostic(const char *);

#endif
