#ifndef SPICEOS_APPLICATION_LIMITS_H
#define SPICEOS_APPLICATION_LIMITS_H
#ifndef CHAR_BIT
#define CHAR_BIT __CHAR_BIT__
#endif
#ifndef SCHAR_MAX
#define SCHAR_MAX __SCHAR_MAX__
#endif
#ifndef SCHAR_MIN
#define SCHAR_MIN (-SCHAR_MAX-1)
#endif
#ifndef UCHAR_MAX
#define UCHAR_MAX (SCHAR_MAX*2+1)
#endif
#ifndef SHRT_MAX
#define SHRT_MAX __SHRT_MAX__
#endif
#ifndef SHRT_MIN
#define SHRT_MIN (-SHRT_MAX-1)
#endif
#ifndef USHRT_MAX
#define USHRT_MAX (SHRT_MAX*2+1)
#endif
#ifndef INT_MAX
#define INT_MAX __INT_MAX__
#endif
#ifndef INT_MIN
#define INT_MIN (-INT_MAX-1)
#endif
#ifndef UINT_MAX
#define UINT_MAX (INT_MAX*2u+1u)
#endif
#ifndef LONG_MAX
#define LONG_MAX __LONG_MAX__
#endif
#ifndef LONG_MIN
#define LONG_MIN (-LONG_MAX-1L)
#endif
#ifndef ULONG_MAX
#define ULONG_MAX (LONG_MAX*2UL+1UL)
#endif
#ifndef LLONG_MAX
#define LLONG_MAX __LONG_LONG_MAX__
#endif
#ifndef LLONG_MIN
#define LLONG_MIN (-LLONG_MAX-1LL)
#endif
#ifndef ULLONG_MAX
#define ULLONG_MAX (LLONG_MAX*2ULL+1ULL)
#endif
#endif
#ifndef CHAR_MIN
#ifdef __CHAR_UNSIGNED__
#define CHAR_MIN 0
#define CHAR_MAX UCHAR_MAX
#else
#define CHAR_MIN SCHAR_MIN
#define CHAR_MAX SCHAR_MAX
#endif
#endif
