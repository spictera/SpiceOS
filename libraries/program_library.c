/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */
#include "program_library.h"
#include "program_image.h"
#include "dos_library.h"
#include <exec/execbase.h>
#include <exec/memory_capability.h>
#include <proto/exec.h>
#include <string.h>

extern void *KernelCodeRoot;
extern void uart_puts(const char *);
typedef struct LoadedProgram {
	unsigned state;
	char path[64];
	void *allocation,*entry;
} LoadedProgram;

static LoadedProgram programs[4];
static volatile uint32_t program_lock;

static void *Load(const char *path,int *error)
{
	if(error)*error = DOS_EINVAL;
	if(!path||!__builtin_cheri_tag_get(path))return NULL;

	size_t offset = __builtin_cheri_offset_get(path),limit = __builtin_cheri_length_get(path);
	if(offset >= limit)return NULL;

	size_t remaining = limit-offset,length = 0;

	while(length < remaining && length < 64 && path[length]) length++;

	if(!length || length >= remaining || length >= 64) return NULL;

	DOSLibrary_t *policy = (DOSLibrary_t *)OpenLibrary(DOS_LIBRARY_NAME, DOS_CONSENT_LIBRARY_VERSION);
	if (policy)
	{
		int result = policy->CheckExecute(path);
		CloseLibrary(&policy->library);
		if (result)
		{
			if (error) *error = result;
			return NULL;
		}
	}

	LoadedProgram *slot = NULL;
	Lock(&program_lock);

	for(unsigned i = 0;i < 4;i++)
		if(programs[i].state && !strcmp(programs[i].path,path))
		{
			void *entry = programs[i].state == 2?programs[i].entry:NULL;
			if(error) *error = entry?0:DOS_EIO;
			Unlock(&program_lock);
			return entry;
		}
	for(unsigned i = 0;i < 4;i++)
		if(!programs[i].state)
		{
			slot = &programs[i];
			slot->state = 1;
			memcpy(slot->path,path,length+1);
			break;
		}

	Unlock(&program_lock);
	if(!slot)
	{	
		if(error)*error = DOS_ENOSPC;
		return NULL;
	}
	DOSLibrary_t *dos = (DOSLibrary_t *)OpenLibrary(DOS_LIBRARY_NAME,DOS_LIBRARY_VERSION);
	DOSFile_t *file = NULL;
	void *allocation = NULL,*entry = NULL;
	int failure = DOS_EIO;

	if(!dos) goto done;
	file = dos->library.version>=DOS_FLAGS_LIBRARY_VERSION ?
        dos->OpenFileFlags(path,DOS_OPEN_READ,&failure) : dos->OpenFile(path,DOS_MODE_READ);
	if(!file)
	{
		if(dos->library.version<DOS_FLAGS_LIBRARY_VERSION)failure = DOS_ENOENT;
		goto done;
	}
	int64_t file_size = dos->SeekFile(file,0,2);
	ProgramImageHeader header;
	size_t image_limit = PROGRAM_IMAGE_LIMIT;
	uint64_t address = PROGRAM_LINK_ADDRESS;
	// Only the installed renderer uses the large WebCore linker layout.
	if(!strcmp(slot->path,PROGRAM_WEBCORE_PATH))
	{
		image_limit = 128u*1024u*1024u;
		address = UINT64_C(0x20000);
	}

	if(file_size < (int64_t)sizeof(header) ||
		file_size > (int64_t)image_limit ||
		dos->SeekFile(file,0,0) ||
		dos->ReadFile(file,&header,sizeof(header)) != sizeof(header) ||
		!ProgramImageValidFor(&header,file_size,address,image_limit))
	{
		failure = DOS_EINVAL;
		goto done;
	}

	const size_t alignment_mask = ~(size_t)65535;
	size_t capacity = MemRepresentable((header.memory_size + 65535) & alignment_mask);
	size_t base_mask = MemAlignmentMask(capacity) & alignment_mask;
	size_t padding = ~base_mask;
	allocation = AllocVec(capacity + padding,MEMF_ANY);

	if(!allocation)
	{
		failure = DOS_ENOSPC;
		goto done;
	}
	uint64_t base = (MemAddress(allocation) + padding) & base_mask;
	uint8_t *image = __builtin_cheri_bounds_set_exact(__builtin_cheri_address_set(allocation,base),capacity);
	if(!__builtin_cheri_tag_get(image)) goto done;
	/* The complete file is read below before publishing the entry point.
	 * Only BSS and representability padding need explicit zeroing. */
	memset(image + file_size,0,capacity - (size_t)file_size);

	if(dos->SeekFile(file,0,0)) goto done;

	for(size_t used = 0;used < (size_t)file_size;)
	{
		size_t remaining_bytes = (size_t)file_size - used;
		/* ReadFile holds the DOS lock until the range request completes.
		 * Release it between chunks of the large resident WebCore image. */
		if(image_limit > PROGRAM_IMAGE_LIMIT && remaining_bytes > 1024u * 1024u)
			remaining_bytes = 1024u * 1024u;
		int64_t n = dos->ReadFile(file,image+used,remaining_bytes);
		if(n <= 0) goto done;
		used += n;
	}
	const ProgramCapReloc *relocs  =(const ProgramCapReloc *)(image+header.reloc_offset);
	for(size_t i = 0;i < header.reloc_size/sizeof(*relocs);i++)
		if(!ProgramRelocValid(&header,&relocs[i]))
		{
			failure = DOS_EINVAL;
			goto done;
		}
	for(size_t i = 0;i < header.reloc_size/sizeof(*relocs);i++)
	{
		const ProgramCapReloc *r = &relocs[i];
		void *root = (r->permissions>>63)?KernelCodeRoot:image;
		void *cap = __builtin_cheri_address_set(root,base+r->object-header.link_address);

		/* Exec's current task ABI uses legacy JALR (PCC-relative authority).
		 * Resident programs are trusted kernel-mode code, like Workbench; retain
		 * the code root so calls into resident libraries remain in PCC bounds. */

		if(!(r->permissions>>63)) cap = __builtin_cheri_bounds_set(cap,r->size);
			cap = __builtin_cheri_address_set(cap,base+r->object-header.link_address+r->offset);
		if(!__builtin_cheri_tag_get(cap))
		{
			failure = DOS_EINVAL;
			goto done;
		}

		if(r->permissions&(UINT64_C(1)<<62))
			cap = __builtin_cheri_perms_and(cap,~(__CHERI_CAP_PERMISSION_PERMIT_STORE__|__CHERI_CAP_PERMISSION_PERMIT_STORE_CAPABILITY__));
		*(void **)(image+r->location-header.link_address) = cap;
	}
	__asm__ volatile("fence rw,rw; fence.i":::"memory");
	entry=__builtin_cheri_address_set(KernelCodeRoot,base);
	entry=__builtin_cheri_address_set(entry,base+header.entry_offset);

	if(!__builtin_cheri_tag_get(entry))
	{
		entry = NULL;
		goto done;
	}
	failure = 0;
done:
	if(file)dos->CloseFile(file);
	if(dos)CloseLibrary(&dos->library);
	Lock(&program_lock);

	if(entry)
	{
		slot->allocation = allocation;
		slot->entry      = entry;
		slot->state      = 2;
	}
	else
	{
		if(allocation)
			FreeVec(allocation);
		slot->state   = 0;
		slot->path[0] = 0;
	}
	Unlock(&program_lock);
	if(error)*error = failure;
	if(entry)
	{
		uart_puts("Program: loaded ");
		uart_puts(path);
		uart_puts("\r\n");
	}
	return entry;
}

ProgramLibrary_t ProgramLibrary={
	.library = {
		.name    = PROGRAM_LIBRARY_NAME,
		.version = PROGRAM_LIBRARY_VERSION
	},
	.Load    = Load
};
