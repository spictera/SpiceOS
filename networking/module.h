#ifndef NETWORKING_MODULE_H
#define NETWORKING_MODULE_H

#include <stdint.h>

#define NETWORKING_MODULE_MAGIC         0x3154454e4f534153ULL
#define NETWORKING_MODULE_VERSION       1
#define NETWORKING_MODULE_ADDRESS       0x81410000ULL
#define NETWORKING_MODULE_RESERVED_SIZE 0xF0000ULL

typedef struct NetworkingModuleHeader {
	uint64_t magic;
	uint64_t version;
	uint64_t entry_offset;
	uint64_t image_size;
	uint64_t bss_offset;
	uint64_t bss_size;
	uint64_t cap_reloc_offset;
	uint64_t cap_reloc_size;
} NetworkingModuleHeader_t;

typedef struct NetworkingModuleCapReloc {
	uint64_t capability_location;
	uint64_t object_base;
	uint64_t offset;
	uint64_t size;
	uint64_t permissions;
} NetworkingModuleCapReloc_t;

_Static_assert(sizeof(NetworkingModuleHeader_t) == 64, "networking module header layout");
_Static_assert(sizeof(NetworkingModuleCapReloc_t) == 40, "networking module capability relocation layout");

#endif
