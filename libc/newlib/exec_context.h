#ifndef SASOS_NEWLIB_EXEC_CONTEXT_H
#define SASOS_NEWLIB_EXEC_CONTEXT_H
#include <stdint.h>
/* Context creation is lazy through __getreent, or explicit for recoverable
 * initialization failure. No shared emergency errno context is used. */
#ifdef __cplusplus
extern "C" {
#endif

int SasosNewlibTaskInit(void);
int SasosNewlibTaskFini(void);
/* Adapter-private identity, reclaimed with the existing per-task context. */
uint32_t *SasosNewlibThreadIdentitySlot(void);
#ifdef __cplusplus
}
#endif

#endif
