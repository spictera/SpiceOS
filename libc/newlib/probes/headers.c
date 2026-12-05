/* Compile against candidate newlib headers, never the host or browser headers. */
#include <stddef.h>
#include <stdint.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <time.h>
#include <sys/types.h>
#include <reent.h>
#ifndef __CHERI_PURE_CAPABILITY__
#error This probe requires the CHERI purecap ABI
#endif
_Static_assert(sizeof(void *) == 16, "128-bit capabilities required");
_Static_assert(sizeof(uintptr_t) == sizeof(void *), "uintptr_t must retain capabilities");
_Static_assert(sizeof(intptr_t) == sizeof(void *), "intptr_t must retain capabilities");
_Static_assert(_Alignof(max_align_t) >= _Alignof(void *), "malloc alignment must cover capabilities");
_Static_assert(sizeof(time_t) >= 8, "64-bit time required");
