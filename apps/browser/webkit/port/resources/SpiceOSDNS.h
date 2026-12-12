#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

int spiceOSResolveIPv4(const char* hostname, size_t length, uint8_t address[4]);

#ifdef __cplusplus
}
#endif
