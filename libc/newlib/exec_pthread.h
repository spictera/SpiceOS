#ifndef SPICEOS_NEWLIB_EXEC_PTHREAD_H
#define SPICEOS_NEWLIB_EXEC_PTHREAD_H

/* Explicit opt-in to a partial adapter. This exposes upstream newlib pthread
 * declarations without advertising general POSIX thread support to the sysroot.
 * Include this before other newlib headers in strict feature profiles.
 * Implemented: joinable and detached lifecycle, stack-size attributes, private mutexes and
 * condition variables with realtime and monotonic deadlines, task-specific
 * keys and once initialization. Timed mutex locks and condition waits require
 * Exec v6. Detachment requires Exec v8.
 * Adapter workers support deferred cancellation at pthread_testcancel, in
 * condition waits (Exec v6) and in joins (Exec v7), with cleanup handlers.
 * pthread_exit is supported only inside workers created by this adapter.
 * Other pthread services are not supplied and must not be inferred. */

#ifndef _POSIX_THREADS
	#define SPICEOS_PTHREAD_TEMP_FEATURE
	#define _POSIX_THREADS 1
#endif

#include "exec_time.h"
#include <pthread.h>

/* Newlib gates these declarations behind a broader Unix feature macro. The
 * explicit SPICEOS adapter implements them without changing its attribute ABI. */
#ifndef PTHREAD_MUTEX_NORMAL
#define PTHREAD_MUTEX_NORMAL 0
#define PTHREAD_MUTEX_RECURSIVE 1
#define PTHREAD_MUTEX_ERRORCHECK 2
#define PTHREAD_MUTEX_DEFAULT 3
#ifdef __cplusplus
extern "C" {
#endif
int pthread_mutexattr_settype(pthread_mutexattr_t *,int);
int pthread_mutexattr_gettype(const pthread_mutexattr_t *,int *);
#ifdef __cplusplus
}
#endif
#endif

#ifndef _POSIX_TIMEOUTS
#ifdef __cplusplus
extern "C" {
#endif
int pthread_mutex_timedlock(pthread_mutex_t *,const struct timespec *);
#ifdef __cplusplus
}
#endif
#endif

/* SPICEOS exposes the GNU timed join extension through this opt-in header. */
#ifdef __cplusplus
extern "C" {
#endif
int pthread_timedjoin_np(pthread_t,void **,const struct timespec *);
#ifdef __cplusplus
}
#endif

#ifndef PTHREAD_DESTRUCTOR_ITERATIONS
#define PTHREAD_DESTRUCTOR_ITERATIONS 4
#endif

/* Constants remain usable without claiming process-shared implementation. */
#ifndef PTHREAD_PROCESS_PRIVATE
#define PTHREAD_PROCESS_PRIVATE 0
#define PTHREAD_PROCESS_SHARED 1
#endif

#ifdef SPICEOS_PTHREAD_TEMP_FEATURE
	#undef _POSIX_THREADS
	#undef SPICEOS_PTHREAD_TEMP_FEATURE
#endif
#endif
