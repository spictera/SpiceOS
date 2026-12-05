#ifndef SASOS_NEWLIB_EXEC_STARTUP_H
#define SASOS_NEWLIB_EXEC_STARTUP_H

#include "exec_context.h"
#include "exec_time.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef int (*SasosNewlibMain)(int,char **);

/* One invocation per resident image. All workers must finish before main exits.
 * The loader entry supplies argc/argv; argv belongs to the caller until return.
 * Returns -1 with no main call when initialization cannot be completed. */

int SasosNewlibRunMain(int argc,char **argv,SasosNewlibMain entry);

#ifdef __cplusplus
}
#endif

#endif
