#ifndef SASOS_NEWLIB_EXEC_ENTROPY_H
#define SASOS_NEWLIB_EXEC_ENTROPY_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

int getentropy(void *buffer, size_t length);

#ifdef __cplusplus
}
#endif

#endif
