#ifndef NET_PLATFORM_H
#define NET_PLATFORM_H
#include <stddef.h>
#include <stdint.h>
#include <stdarg.h>
void *NetCalloc(size_t n, size_t bytes);
void NetFree(void *p);
int NetSnprintf(char *out, size_t n, const char *fmt, ...);
#endif
