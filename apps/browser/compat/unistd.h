#ifndef BROWSER_UNISTD_H
#define BROWSER_UNISTD_H
#include <stddef.h>
typedef long ssize_t;
ssize_t readlink(const char *,char *,size_t);
int getpid(void);
#endif
