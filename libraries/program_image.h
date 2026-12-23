/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */
#ifndef SPICEOS_PROGRAM_IMAGE_H
#define SPICEOS_PROGRAM_IMAGE_H

#include <stddef.h>
#include <stdint.h>

#define PROGRAM_IMAGE_MAGIC   UINT64_C(0x315050414f534153)
#define PROGRAM_IMAGE_VERSION 1
#ifdef SPICEOS_WEBCORE_SMOKE
#define PROGRAM_LINK_ADDRESS  UINT64_C(0x20000)
#define PROGRAM_IMAGE_LIMIT   (128u*1024u*1024u)
#else
#define PROGRAM_LINK_ADDRESS  UINT64_C(0x10000)
#define PROGRAM_IMAGE_LIMIT   (64u*1024u*1024u)
#endif

typedef struct ProgramImageHeader {
	uint64_t magic,version,link_address,image_size,memory_size,entry_offset,reloc_offset,reloc_size;
} ProgramImageHeader;

typedef struct ProgramCapReloc {
	uint64_t location,object,offset,size,permissions;
} ProgramCapReloc;

_Static_assert(sizeof(ProgramImageHeader) == 64,"program header layout");
_Static_assert(sizeof(ProgramCapReloc) == 40,"program relocation layout");

static inline int ProgramImageValidFor(const ProgramImageHeader *h,size_t file_size,uint64_t address,size_t limit)
{
	return h &&
		h->magic        == PROGRAM_IMAGE_MAGIC &&
		h->version      == PROGRAM_IMAGE_VERSION &&
		h->link_address == address &&
		h->image_size   >= sizeof(*h) &&
		h->image_size   == file_size &&
		h->image_size   <= h->memory_size &&
		h->memory_size  <= limit &&
		h->entry_offset >= sizeof(*h) &&
		h->entry_offset <  h->image_size &&
		h->reloc_offset <= h->image_size &&
		!(h->reloc_offset%16) &&
		h->reloc_size<=h->image_size-h->reloc_offset &&
		!(h->reloc_size%sizeof(ProgramCapReloc));
}

static inline int ProgramImageValid(const ProgramImageHeader *h,size_t file_size)
{
	return ProgramImageValidFor(h,file_size,PROGRAM_LINK_ADDRESS,PROGRAM_IMAGE_LIMIT);
}

static inline int ProgramRelocValid(const ProgramImageHeader *h,const ProgramCapReloc *r)
{
	return r &&
		r->location >= h->link_address &&
		r->location-h->link_address <= h->memory_size-16 &&
		!(r->location%16) &&
		r->object >= h->link_address &&
		r->object-h->link_address <= h->memory_size &&
		r->size <= h->memory_size-(r->object-h->link_address) &&
		r->offset <= r->size;
}
#endif
