#ifndef SPICEOS_NEWLIB_EXEC_STARTUP_H
#define SPICEOS_NEWLIB_EXEC_STARTUP_H

#include "exec_context.h"
#include "exec_time.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef int (*SpiceOSNewlibMain)(int,char **);

/* One invocation per resident image. All workers must finish before main exits.
 * The loader entry supplies argc/argv; argv belongs to the caller until return.
 * Returns -1 with no main call when initialization cannot be completed. */

int SpiceOSNewlibRunMain(int argc,char **argv,SpiceOSNewlibMain entry);

#ifdef __cplusplus
}
#endif

#endif
