#ifndef LIBRARY_H
#define LIBRARY_H

#include <stdint.h>

typedef struct Library {
	const char *name;
	uint16_t version;
	uint16_t revision;
	uint32_t open_count;
} Library_t;

Library_t *OpenLibrary(const char *name, uint16_t minimum_version);
int CloseLibrary(Library_t *library);

#endif
