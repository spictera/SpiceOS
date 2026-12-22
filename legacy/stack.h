#ifndef SPICEOS_LEGACY_STACK_H
#define SPICEOS_LEGACY_STACK_H

#include <stdint.h>
#include <stddef.h>
#include "exec/legacy_compat.h"

/* Initial guest stack layout for a legacy compartment.
 *
 * Both the kernel runtime (legacy/library.c) and the host runner
 * (tools/run_legacy_sample_host.c) start a guest the same way:
 *
 *   - the guest stack lives in [LEGACY_STACK_TOP - LEGACY_STACK_SIZE,
 *     LEGACY_STACK_TOP), inside the arena;
 *   - for the Linux personality the RV32 Linux ABI expects sp to point at
 *     `argc`, followed by argv[] pointers, a NULL terminator, an empty envp
 *     (NULL terminator), the auxiliary vector, then the argument strings.
 *     sp is 16-byte aligned as the RV psABI requires.
 *
 * The auxiliary vector matters: musl's __init_tls reads AT_PHDR/AT_PHNUM/
 * AT_PHENT to locate the PT_TLS program header and set `tp` (the thread
 * pointer). Without a usable auxv, musl leaves tp = 0 and later crashes in
 * exit()/pthread_self().
 *
 * This helper writes that layout into the arena and returns the initial sp.
 * The arena must already be zeroed and its guest image loaded. Returns 0 when
 * the arguments do not fit.
 *
 * `arena_base` is the host pointer for guest address LEGACY_BASE_ADDRESS.
 */

/* Auxiliary-vector information the Linux ABI exposes on the initial stack. */
typedef struct LegacyAuxv {
	uint32_t phdr;      /* guest address of the program header table (0 = none) */
	uint32_t phnum;
	uint32_t phent;
	uint32_t pagesz;
	uint32_t entry;
	uint32_t random;    /* guest address of 16 random bytes (0 = none) */
} LegacyAuxv_t;

/* AT_* auxv keys (asm-generic/auxvec.h). */
#define LEGACY_AT_NULL    0u
#define LEGACY_AT_PHDR    3u
#define LEGACY_AT_PHENT   4u
#define LEGACY_AT_PHNUM   5u
#define LEGACY_AT_PAGESZ  6u
#define LEGACY_AT_ENTRY   9u
#define LEGACY_AT_RANDOM  25u

/* Last network of auxv pairs we emit: up to 7 entries (12 bytes each) plus the
 * AT_NULL terminator. */
#define LEGACY_AUXV_MAX_PAIRS 8u

static inline uint32_t LegacySetupStack(uint8_t *arena_base, uint32_t arena_size,
	uint32_t personality,
	uint32_t argument_count, const char *const *arguments,
	const LegacyAuxv_t *auxv)
{
	if (!arena_base || arena_size < LEGACY_STACK_SIZE)
		return 0;
	uint32_t stack_top = (uint32_t)LEGACY_STACK_TOP;
	uint32_t stack_bottom = stack_top - LEGACY_STACK_SIZE;

	if (personality != LEGACY_PERSONALITY_LINUX)
	{
		/* Amiga/AROS guests get a plain empty stack; their startup stub does
		 * not read an argc/argv frame. Leave sp 16-byte aligned at the top. */
		return (stack_top & ~15u) - 16u;
	}

	uint32_t args = argument_count;
	if (args > LEGACY_MAX_ARGS) args = LEGACY_MAX_ARGS;

	/* Build the auxv pair table from whatever information the loader has. */
	uint32_t aux[LEGACY_AUXV_MAX_PAIRS][2];
	uint32_t aux_count = 0;
	if (auxv)
	{
		if (auxv->phdr)
		{
			aux[aux_count][0] = LEGACY_AT_PHDR; aux[aux_count][1] = auxv->phdr; aux_count++;
			aux[aux_count][0] = LEGACY_AT_PHENT; aux[aux_count][1] = auxv->phent; aux_count++;
			aux[aux_count][0] = LEGACY_AT_PHNUM; aux[aux_count][1] = auxv->phnum; aux_count++;
		}
		aux[aux_count][0] = LEGACY_AT_PAGESZ; aux[aux_count][1] = auxv->pagesz ? auxv->pagesz : LEGACY_PAGE_SIZE; aux_count++;
		if (auxv->entry)
		{
			aux[aux_count][0] = LEGACY_AT_ENTRY; aux[aux_count][1] = auxv->entry; aux_count++;
		}
		if (auxv->random)
		{
			aux[aux_count][0] = LEGACY_AT_RANDOM; aux[aux_count][1] = auxv->random; aux_count++;
		}
	}
	/* Terminator pair. */
	aux[aux_count][0] = LEGACY_AT_NULL; aux[aux_count][1] = 0; aux_count++;

	/* Compute the string bytes so the whole frame can be placed with argc at
	 * a 16-byte-aligned address. */
	uint32_t string_bytes = 0;
	for (uint32_t i = 0; i < args; i++)
	{
		const char *text = arguments ? arguments[i] : 0;
		if (!text) text = "";
		uint32_t length = 0;
		while (text[length]) length++;
		string_bytes += length + 1;
	}
	/* Frame words between argc and the strings:
	 *   argc (1) + argv pointers (args) + argv NULL (1) + envp NULL (1) +
	 *   auxv pairs (aux_count * 2). */
	uint32_t frame_words = 1 + args + 1 + 1 + aux_count * 2;
	uint32_t frame_bytes = frame_words * 4u;
	uint32_t total = string_bytes + frame_bytes;
	if (total > LEGACY_STACK_SIZE - 64u)
		return 0;

	/* Place the frame so its start (argc) is 16-byte aligned. */
	uint32_t frame_start = (stack_top - total) & ~15u;
	if (frame_start < stack_bottom + 16u)
		return 0;

	/* Write strings after the frame, in order. */
	uint32_t string_addresses[LEGACY_MAX_ARGS];
	uint32_t cursor = frame_start + frame_bytes;
	for (uint32_t i = 0; i < args; i++)
	{
		const char *text = arguments ? arguments[i] : 0;
		if (!text) text = "";
		uint32_t length = 0;
		while (text[length]) length++;
		string_addresses[i] = cursor;
		uint8_t *destination = arena_base + (cursor - (uint32_t)LEGACY_BASE_ADDRESS);
		for (uint32_t j = 0; j <= length; j++) destination[j] = (uint8_t)text[j];
		cursor += length + 1;
	}

	/* Lay out the words from frame_start upward. */
	uint32_t word = frame_start;
	*(uint32_t *)(arena_base + (word - (uint32_t)LEGACY_BASE_ADDRESS)) = args;
	word += 4;
	for (uint32_t i = 0; i < args; i++)
	{
		*(uint32_t *)(arena_base + (word - (uint32_t)LEGACY_BASE_ADDRESS)) = string_addresses[i];
		word += 4;
	}
	/* argv[argc] = NULL */
	*(uint32_t *)(arena_base + (word - (uint32_t)LEGACY_BASE_ADDRESS)) = 0;
	word += 4;
	/* envp[0] = NULL */
	*(uint32_t *)(arena_base + (word - (uint32_t)LEGACY_BASE_ADDRESS)) = 0;
	word += 4;
	for (uint32_t i = 0; i < aux_count; i++)
	{
		*(uint32_t *)(arena_base + (word - (uint32_t)LEGACY_BASE_ADDRESS)) = aux[i][0];
		word += 4;
		*(uint32_t *)(arena_base + (word - (uint32_t)LEGACY_BASE_ADDRESS)) = aux[i][1];
		word += 4;
	}
	return frame_start;
}

#endif /* SPICEOS_LEGACY_STACK_H */
