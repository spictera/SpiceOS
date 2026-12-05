#ifndef PLATFORM_GOLDFISH_RTC_H
#define PLATFORM_GOLDFISH_RTC_H
#include <stdint.h>
/* Existing READ command returns seconds. This additive command returns the
 * native Goldfish RTC nanosecond count without changing existing callers. */
#define RTC_CMD_READ_NANOSECONDS 0x4301u
uint64_t PlatformRTCNanoseconds(void);
uint64_t PlatformRTCUnixTime(void);
#endif
