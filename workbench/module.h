#ifndef WORKBENCH_MODULE_H
#define WORKBENCH_MODULE_H

#include <stdint.h>

#define WORKBENCH_MODULE_MAGIC 0x314257534f534153ULL
#define WORKBENCH_MODULE_VERSION 1
#define WORKBENCH_MODULE_ADDRESS 0x81500000ULL
#define WORKBENCH_MODULE_RESERVED_SIZE 0x800000ULL
#define WORKBENCH_PROGRAM_PATH "Workbench"

typedef struct WorkbenchModuleHeader {
	uint64_t magic;
	uint64_t version;
	uint64_t entry_offset;
	uint64_t image_size;
	uint64_t bss_offset;
	uint64_t bss_size;
	uint64_t cap_reloc_offset;
	uint64_t cap_reloc_size;
} WorkbenchModuleHeader_t;

typedef struct WorkbenchModuleCapReloc {
	uint64_t capability_location;
	uint64_t object_base;
	uint64_t offset;
	uint64_t size;
	uint64_t permissions;
} WorkbenchModuleCapReloc_t;

_Static_assert(sizeof(WorkbenchModuleHeader_t) == 64,
	"workbench module header layout");
_Static_assert(sizeof(WorkbenchModuleCapReloc_t) == 40,
	"workbench module capability relocation layout");

#endif
