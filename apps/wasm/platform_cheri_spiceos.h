#ifndef PLATFORM_CHERI_SPICEOS_H
#define PLATFORM_CHERI_SPICEOS_H
#include <assert.h>
#include <ctype.h>
#include <inttypes.h>
#include <limits.h>
#include <math.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef uintptr_t korp_tid;
typedef unsigned korp_mutex;
typedef unsigned korp_cond, korp_rwlock, korp_sem;
typedef int os_file_handle;
typedef int os_raw_file_handle;
typedef void *os_dir_stream;
#define os_getpagesize() 4096
#define OS_THREAD_MUTEX_INITIALIZER 0
#define os_thread_local_attribute
#define BH_HAS_DLFCN 0
static inline os_file_handle os_get_invalid_handle(void) { return -1; }
#endif
