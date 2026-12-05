#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
#ifndef BROWSER_TIME_H
#define BROWSER_TIME_H
typedef long time_t;
time_t time(time_t *);
struct timespec {time_t tv_sec;long tv_nsec;};
struct tm {int tm_sec,tm_min,tm_hour,tm_mday,tm_mon,tm_year,tm_wday,tm_yday,tm_isdst;long tm_gmtoff;const char *tm_zone;};
#define CLOCK_MONOTONIC 1
#define CLOCK_REALTIME 0
int clock_gettime(int,struct timespec *);
struct tm *gmtime_r(const time_t *,struct tm *);
struct tm *localtime_r(const time_t *,struct tm *);
time_t mktime(struct tm *);
double difftime(time_t,time_t);
#endif

#ifdef __cplusplus
}
#endif

#ifndef SPICEOS_LOCALE_T
#define SPICEOS_LOCALE_T
typedef void *locale_t;
#endif
