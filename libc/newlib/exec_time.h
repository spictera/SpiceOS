#ifndef SPICEOS_NEWLIB_EXEC_TIME_H
#define SPICEOS_NEWLIB_EXEC_TIME_H

/* SPICEOS exposes selected POSIX clocks through its runtime adapter. */

#ifndef _POSIX_TIMERS
	#define _POSIX_TIMERS 1
#endif
#ifndef _POSIX_MONOTONIC_CLOCK
	#define _POSIX_MONOTONIC_CLOCK 1
#endif

#include <time.h>
#include <sys/time.h>
#include <stdint.h>

#ifndef CLOCK_THREAD_CPUTIME_ID
#define CLOCK_THREAD_CPUTIME_ID 3
#endif

#ifdef __cplusplus
extern "C" {
#endif

#ifndef _POSIX_CLOCK_SELECTION
int clock_nanosleep(clockid_t clock,int flags,const struct timespec *request, struct timespec *remaining);
#endif

/* Runtime adapter helper. Callers validate the absolute timespec. */
int SpiceOSNewlibDeadlineTicks(clockid_t clock,const struct timespec *absolute,uint64_t *deadline);

#ifdef __cplusplus
}
#endif

#endif
