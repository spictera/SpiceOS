#ifndef SPICEOS_LEGACY_ELF_H
#define SPICEOS_LEGACY_ELF_H

#include <stddef.h>
#include <stdint.h>
#include "exec/legacy_compat.h"

/* Minimal, bounded ELF32 (little-endian, RISC-V) reader for legacy images.
 * Only program headers of type PT_LOAD are consumed; section headers are
 * ignored so stripped binaries work and hostile files cannot steer the loader
 * through section metadata. All offsets are validated against the file size
 * before use. This file is shared by the kernel runtime and host tests. */

#define LEGACY_ELF_MAGIC0 0x7Fu
#define LEGACY_ELF_MAGIC1 'E'
#define LEGACY_ELF_MAGIC2 'L'
#define LEGACY_ELF_MAGIC3 'F'
#define LEGACY_ELFCLASS32 1u
#define LEGACY_ELFCLASS64 2u
#define LEGACY_ELFDATA2LSB 1u
#define LEGACY_ET_EXEC 2u
#define LEGACY_EM_RISCV 243u
#define LEGACY_PT_LOAD 1u
#define LEGACY_PT_INTERP 3u
#define LEGACY_PT_DYNAMIC 2u
#define LEGACY_PF_X 1u
#define LEGACY_PF_W 2u
#define LEGACY_PF_R 4u

#define LEGACY_ELF_MAX_LOADS 16u
#define LEGACY_ELF_MAX_FILE  (LEGACY_IMAGE_LIMIT)

typedef struct LegacyElfHeader {
	uint8_t  ident[16];
	uint16_t type;
	uint16_t machine;
	uint32_t version;
	uint32_t entry;
	uint32_t phoff;
	uint32_t shoff;
	uint32_t flags;
	uint16_t ehsize;
	uint16_t phentsize;
	uint16_t phnum;
	uint16_t shentsize;
	uint16_t shnum;
	uint16_t shstrndx;
} LegacyElf32_Ehdr;

typedef struct LegacyElfProgramHeader {
	uint32_t type;
	uint32_t offset;
	uint32_t vaddr;
	uint32_t paddr;
	uint32_t filesz;
	uint32_t memsz;
	uint32_t flags;
	uint32_t align;
} LegacyElf32_Phdr;

/* Parsed view of one PT_LOAD segment. */
typedef struct LegacySegment {
	uint32_t vaddr;
	uint32_t filesz;
	uint32_t memsz;
	uint32_t flags;
	uint32_t offset;
} LegacySegment_t;

typedef struct LegacyImage {
	uint32_t entry;
	uint32_t segment_count;
	LegacySegment_t segments[LEGACY_ELF_MAX_LOADS];
	uint32_t load_low;      /* Lowest loaded vaddr (inclusive) */
	uint32_t load_high;     /* Highest loaded vaddr (exclusive) */
	uint32_t has_interpreter; /* PT_INTERP present (dynamic-linked image) */
	uint32_t has_dynamic;     /* PT_DYNAMIC present */
	uint32_t phdr_offset;     /* file offset of the program header table */
	uint16_t phdr_count;      /* number of program headers */
	uint16_t phdr_entry;      /* sizeof(LegacyElf32_Phdr) */
} LegacyImage_t;

/* Guess a compartment personality from the parsed ELF. A dynamic-linked image
 * (PT_INTERP or PT_DYNAMIC) almost certainly expects the Linux user ABI; a
 * static image defaults to the Amiga/AROS personality. Callers should pass an
 * explicit personality when they know better (LegacyRunOptions_t.personality). */
static inline uint32_t LegacyElfPersonality(const LegacyImage_t *image)
{
	return (image && (image->has_interpreter || image->has_dynamic))
		? LEGACY_PERSONALITY_LINUX : LEGACY_PERSONALITY_AMIGA;
}

static inline uint16_t LegacyRead16(const uint8_t *p)
{
	return (uint16_t)p[0] | (uint16_t)((uint16_t)p[1] << 8);
}

static inline uint32_t LegacyRead32(const uint8_t *p)
{
	return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
		((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

/* Returns 1 if the header is a well-formed legacy RISC-V ELF32 header.
 * This is a cheap sniff used before reading the whole file. */
static inline int LegacyElfHeaderValid(const uint8_t *bytes, size_t length)
{
	if (!bytes || length < sizeof(LegacyElf32_Ehdr))
		return 0;
	if (bytes[0] != LEGACY_ELF_MAGIC0 || bytes[1] != LEGACY_ELF_MAGIC1 ||
		bytes[2] != LEGACY_ELF_MAGIC2 || bytes[3] != LEGACY_ELF_MAGIC3)
		return 0;
	if (bytes[4] != LEGACY_ELFCLASS32 || bytes[5] != LEGACY_ELFDATA2LSB)
		return 0;
	if (bytes[6] != 1 /* EV_CURRENT */ || bytes[7] != 0 /* SYSV ABI */)
		return 0;
	uint16_t type = LegacyRead16(bytes + 16);
	uint16_t machine = LegacyRead16(bytes + 18);
	uint32_t version = LegacyRead32(bytes + 20);
	uint32_t flags = LegacyRead32(bytes + 36);
	uint16_t ehsize = LegacyRead16(bytes + 40);
	uint16_t phentsize = LegacyRead16(bytes + 42);
	uint16_t phnum = LegacyRead16(bytes + 44);
	if (type != LEGACY_ET_EXEC || machine != LEGACY_EM_RISCV)
		return 0;
	if (version != 1 || flags & LEGACY_ELF_FLAG_CHERIABI)
		return 0;
	if (ehsize != sizeof(LegacyElf32_Ehdr) ||
		phentsize != sizeof(LegacyElf32_Phdr) || phnum == 0)
		return 0;
	return 1;
}

/* Parse the program headers and compute the load range and entry point.
 * Returns 1 on success, 0 on any structural error. */
static inline int LegacyElfParse(const uint8_t *file, size_t length, LegacyImage_t *image)
{
	if (!image || !LegacyElfHeaderValid(file, length))
		return 0;
	uint32_t phoff = LegacyRead32(file + 28);
	uint16_t phentsize = LegacyRead16(file + 42);
	uint16_t phnum = LegacyRead16(file + 44);
	if (phnum > LEGACY_ELF_MAX_LOADS)
		return 0;
	if (phoff > length || (uint64_t)phnum * phentsize > length - phoff)
		return 0;

	uint32_t entry = LegacyRead32(file + 24);
	if (entry < LEGACY_BASE_ADDRESS || entry >= LEGACY_STACK_TOP)
		return 0;

	LegacyImage_t parsed = { 0 };
	parsed.entry = entry;
	parsed.phdr_offset = phoff;
	parsed.phdr_count = phnum;
	parsed.phdr_entry = phentsize;
	uint32_t low = UINT32_MAX, high = 0;

	for (uint16_t i = 0; i < phnum; i++)
	{
		const uint8_t *raw = file + phoff + (size_t)i * phentsize;
		LegacyElf32_Phdr ph;
		ph.type   = LegacyRead32(raw + 0);
		ph.offset = LegacyRead32(raw + 4);
		ph.vaddr  = LegacyRead32(raw + 8);
		ph.paddr  = LegacyRead32(raw + 12);
		ph.filesz = LegacyRead32(raw + 16);
		ph.memsz  = LegacyRead32(raw + 20);
		ph.flags  = LegacyRead32(raw + 24);
		ph.align  = LegacyRead32(raw + 28);
		if (ph.type == LEGACY_PT_INTERP)
		{
			parsed.has_interpreter = 1;
			continue;
		}
		if (ph.type == LEGACY_PT_DYNAMIC)
		{
			parsed.has_dynamic = 1;
			continue;
		}
		if (ph.type != LEGACY_PT_LOAD)
			continue;
		if (ph.filesz > ph.memsz)
			return 0;
		/* Segments must live in the guest image window, below the stack. */
		if (ph.vaddr < LEGACY_BASE_ADDRESS || ph.vaddr >= LEGACY_STACK_TOP || ph.memsz > LEGACY_STACK_TOP - ph.vaddr)
			return 0;
		if (ph.offset > length || ph.filesz > length - ph.offset)
			return 0;
		if (parsed.segment_count >= LEGACY_ELF_MAX_LOADS)
			return 0;
		if (ph.memsz)
		{
			if (ph.vaddr < low) low = ph.vaddr;
			uint32_t end = ph.vaddr + ph.memsz;
			if (end > high) high = end;
		}
		LegacySegment_t *seg = &parsed.segments[parsed.segment_count++];
		seg->vaddr = ph.vaddr;
		seg->filesz = ph.filesz;
		seg->memsz = ph.memsz;
		seg->flags = ph.flags;
		seg->offset = ph.offset;
	}
	if (parsed.segment_count == 0 || low >= high)
		return 0;
	if (entry < low || entry >= high)
		return 0;
	parsed.load_low = low;
	parsed.load_high = high;
	*image = parsed;
	return 1;
}

/* Cheap sniff used by launchers: 1 when the bytes look like a legacy
 * (non-CHERI) RISC-V ELF32 image legacy.library can execute. */
static inline int LegacyImageRecognised(const void *header, size_t length)
{
	return LegacyElfHeaderValid((const uint8_t *)header, length);
}

/* Copy the image's program header table into the arena so the Linux personality
 * can report AT_PHDR (musl reads PT_TLS from it to set the thread pointer).
 * The table is placed just above the loaded image, aligned to 16 bytes; the
 * next free area (the heap) starts after it. Returns the guest address of the
 * table, or 0 on failure. */
static inline uint32_t LegacyElfPlacePhdrs(uint8_t *arena_base, uint32_t arena_size,
	const uint8_t *file, const LegacyImage_t *image, uint32_t *new_load_high)
{
	if (!arena_base || !file || !image || !image->phdr_count || !image->phdr_entry)
		return 0;
	uint32_t bytes = (uint32_t)image->phdr_count * image->phdr_entry;
	uint32_t address = (image->load_high + 15u) & ~15u;
	if (address < LEGACY_BASE_ADDRESS || address - LEGACY_BASE_ADDRESS > arena_size)
		return 0;
	if (bytes > arena_size - (address - LEGACY_BASE_ADDRESS))
		return 0;
	uint8_t *destination = arena_base + (address - LEGACY_BASE_ADDRESS);
	for (uint32_t i = 0; i < bytes; i++)
		destination[i] = file[image->phdr_offset + i];
	if (new_load_high)
		*new_load_high = address + bytes;
	return address;
}

#endif /* SPICEOS_LEGACY_ELF_H */
