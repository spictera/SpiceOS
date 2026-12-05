/* Minimal freestanding routines not already provided by kernel_string.o
 * (which supplies memcpy/memcmp/strcmp). Capability-safe: they operate on
 * byte capabilities without narrowing. */
#include <stddef.h>

void *memset(void *destination, int value, size_t length)
{
	unsigned char *target = destination;
	for (size_t index = 0; index < length; index++) {
		target[index] = (unsigned char)value;
	}
	return destination;
}
