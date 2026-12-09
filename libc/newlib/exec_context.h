#ifndef SPICEOS_NEWLIB_EXEC_CONTEXT_H
#define SPICEOS_NEWLIB_EXEC_CONTEXT_H
#include <stdbool.h>
#include <stdint.h>
/* Context creation is lazy through __getreent, or explicit for recoverable
 * initialization failure. No shared emergency errno context is used. */
#ifdef __cplusplus
extern "C" {
#endif

int SpiceOSNewlibTaskInit(void);
int SpiceOSNewlibTaskFini(void);
/* Crash reporting uses the existing context without allocating one. */
void SpiceOSNewlibMarkTaskCrashing(void);
bool SpiceOSNewlibTaskIsCrashing(void);
/* Adapter-private identity, reclaimed with the existing per-task context. */
uint32_t *SpiceOSNewlibThreadIdentitySlot(void);
#ifdef __cplusplus
}
#endif

#endif
