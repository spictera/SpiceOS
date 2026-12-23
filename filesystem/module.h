/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */
#ifndef SPICEOS_FILESYSTEM_MODULE_H
#define SPICEOS_FILESYSTEM_MODULE_H

#include <stdint.h>

#define SPICE_FS_MODULE_MAGIC 0x315346534f534153ULL
#define SPICE_FS_MODULE_VERSION 1
#define SPICE_FS_MODULE_ADDRESS 0x81000000ULL
#define SPICE_FS_MODULE_RESERVED_SIZE 0x410000ULL

typedef struct SpiceFSModuleHeader {
	uint64_t magic;
	uint64_t version;
	uint64_t entry_offset;
	uint64_t image_size;
	uint64_t bss_offset;
	uint64_t bss_size;
	uint64_t cap_reloc_offset;
	uint64_t cap_reloc_size;
} SpiceFSModuleHeader_t;

typedef struct SpiceFSModuleCapReloc {
	uint64_t capability_location;
	uint64_t object_base;
	uint64_t offset;
	uint64_t size;
	uint64_t permissions;
} SpiceFSModuleCapReloc_t;

_Static_assert(sizeof(SpiceFSModuleHeader_t) == 64,
	"filesystem module header layout");
_Static_assert(sizeof(SpiceFSModuleCapReloc_t) == 40,
	"filesystem module capability relocation layout");

#endif