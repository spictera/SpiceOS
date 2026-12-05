#ifndef SASOS_FILESYSTEM_MODULE_H
#define SASOS_FILESYSTEM_MODULE_H

#include <stdint.h>

#define SASOS_FS_MODULE_MAGIC 0x315346534f534153ULL
#define SASOS_FS_MODULE_VERSION 1
#define SASOS_FS_MODULE_ADDRESS 0x81000000ULL
#define SASOS_FS_MODULE_RESERVED_SIZE 0x410000ULL

typedef struct SasosFSModuleHeader {
	uint64_t magic;
	uint64_t version;
	uint64_t entry_offset;
	uint64_t image_size;
	uint64_t bss_offset;
	uint64_t bss_size;
	uint64_t cap_reloc_offset;
	uint64_t cap_reloc_size;
} SasosFSModuleHeader_t;

typedef struct SasosFSModuleCapReloc {
	uint64_t capability_location;
	uint64_t object_base;
	uint64_t offset;
	uint64_t size;
	uint64_t permissions;
} SasosFSModuleCapReloc_t;

_Static_assert(sizeof(SasosFSModuleHeader_t) == 64,
	"filesystem module header layout");
_Static_assert(sizeof(SasosFSModuleCapReloc_t) == 40,
	"filesystem module capability relocation layout");

#endif