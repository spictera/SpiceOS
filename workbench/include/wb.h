#ifndef WB_H
#define WB_H

/* Shared Workbench result codes and serial diagnostics. */

#include <stdint.h>

#define WB_OK 0
#define WB_EINVAL -1
#define WB_ENOMEM -2

void uart_puts(const char *text);

#endif
