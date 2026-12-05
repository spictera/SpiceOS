#include <stddef.h>

void *memset(void *destination, int value, size_t length)
{
	unsigned char *target = destination;
	for (size_t index = 0; index < length; index++) 
	{
		target[index] = (unsigned char)value;
	}
	return destination;
}
