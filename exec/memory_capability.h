/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */

#ifndef EXEC_MEMORY_CAPABILITY_H
#define EXEC_MEMORY_CAPABILITY_H
#include <stddef.h>
#include <stdint.h>
/* Host tests exercise allocation algorithms, not CHERI protection. */
#if defined(__CHERI_PURE_CAPABILITY__)
#define EXEC_MEM_DATA_PERMS (__CHERI_CAP_PERMISSION_GLOBAL__ | \
	__CHERI_CAP_PERMISSION_PERMIT_LOAD__ | __CHERI_CAP_PERMISSION_PERMIT_STORE__ | \
	__CHERI_CAP_PERMISSION_PERMIT_LOAD_CAPABILITY__ | \
	__CHERI_CAP_PERMISSION_PERMIT_STORE_CAPABILITY__ | __CHERI_CAP_PERMISSION_PERMIT_STORE_LOCAL__)
static inline uint64_t MemAddress(const void *p) 
{ 
	return __builtin_cheri_address_get(p); 
}
static inline int MemTagged(const void *p)
{ 
	return p && __builtin_cheri_tag_get(p) && !__builtin_cheri_sealed_get(p); 
}
static inline size_t MemRepresentable(size_t n)
{ 
	return __builtin_cheri_round_representable_length(n); 
}
static inline size_t MemAlignmentMask(size_t n)
{ 
	return __builtin_cheri_representable_alignment_mask(n); 
}
static inline int MemCovers(const void *p, size_t n, size_t perms)
{
	if (!MemTagged(p) || (__builtin_cheri_perms_get(p) & perms) != perms) return 0;
	uint64_t a = MemAddress(p), b = __builtin_cheri_base_get(p);
	size_t length = __builtin_cheri_length_get(p);
	return a >= b && a - b <= length && n <= length - (a - b);
}
static inline void *MemDerive(void *root, uint64_t address, size_t bytes)
{
	void *p = __builtin_cheri_address_set(root, address);
	p = __builtin_cheri_bounds_set_exact(p, bytes);
	return __builtin_cheri_tag_get(p) ? __builtin_cheri_perms_and(p, EXEC_MEM_DATA_PERMS) : NULL;
}
static inline void *MemOpaque(void *p, size_t bytes)
{
	p = __builtin_cheri_bounds_set_exact(p, bytes);
	return __builtin_cheri_tag_get(p) ? __builtin_cheri_perms_and(p, __CHERI_CAP_PERMISSION_GLOBAL__) : NULL;
}
static inline int MemAllocationCap(const void *p, size_t bounded)
{
	return MemCovers(p, bounded, __CHERI_CAP_PERMISSION_PERMIT_LOAD__ | __CHERI_CAP_PERMISSION_PERMIT_STORE__) &&
		__builtin_cheri_base_get(p) == MemAddress(p) && __builtin_cheri_length_get(p) == bounded;
}
#elif defined(EXEC_MEMORY_HOST_TEST)
#define EXEC_MEM_DATA_PERMS 0u
static inline uint64_t MemAddress(const void *p) 
{ 
	return (uintptr_t)p; 
}
static inline int MemTagged(const void *p) 
{ 
	return p != NULL; 
}
static inline size_t MemRepresentable(size_t n) 
{ 
	return n; 
}
static inline size_t MemAlignmentMask(size_t n) 
{ 
	(void)n; 
	return SIZE_MAX; 
}
static inline int MemCovers(const void *p, size_t n, size_t perms)
{ 
	(void)n; 
	(void)perms; 
	return p != NULL; 
}
static inline void *MemDerive(void *root, uint64_t address, size_t bytes)
{ 
	(void)bytes; 
	return (unsigned char *)root + (address - MemAddress(root)); 
}
static inline void *MemOpaque(void *p, size_t bytes) 
{ 
	(void)bytes; 
	return p; 
}
static inline int MemAllocationCap(const void *p, size_t bounded) 
{ 
	(void)bounded; 
	return p != NULL; 
}
#else
#error "Exec memory requires CHERI purecap (or EXEC_MEMORY_HOST_TEST for algorithm tests)"
#endif
#endif
