/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */

#ifndef EXEC_MEMORY_H
#define EXEC_MEMORY_H
#include <stddef.h>
#include <stdint.h>
#include <exec/lists.h>
#include "memory_page.h"

#define EXEC_MEMORY_LIBRARY_VERSION 3u

#define MEMF_ANY       0u
#define MEMF_PUBLIC    (1u << 0)
#define MEMF_CHIP      (1u << 1) /* Unsupported on this platform. */
#define MEMF_FAST      (1u << 2)
#define MEMF_CLEAR     (1u << 16)
#define MEMF_LARGEST   (1u << 17)
#define MEMF_TOTAL     (1u << 19)
#define EXEC_MEMORY_MAX_REGIONS 16u
#define EXEC_MEMORY_MAX_PAGES 262144u

typedef struct ExecMemList ExecMemList_t;

/* Allocations are non-executable data capabilities. Free returns 1 on success,
 * 0 for invalid pointers, sizes, or the wrong allocation API. Free(NULL) is OK.
 * AllocAbs needs an unsealed capability covering the requested address range.
 * Region handles are opaque, non-dereferenceable capabilities. */
void *ExecAllocMem(size_t bytes, uint32_t requirements);
int ExecFreeMem(void *memory, size_t bytes);
void *ExecAllocVec(size_t bytes, uint32_t requirements);
int ExecFreeVec(void *memory);
size_t ExecAvailMem(uint32_t requirements);
void *ExecAllocAbs(size_t bytes, const void *location);
ExecMemList_t *ExecCreateMemList(void *memory, size_t bytes, uint32_t attributes, int8_t priority, const char *name);
int ExecAddMemList(ExecMemList_t *list);
int ExecRemMemList(ExecMemList_t *list);
void *ExecCreatePool(uint32_t requirements, uint32_t puddleSize, uint32_t threshSize);
void  ExecDeletePool(void *poolHeader);
void *ExecAllocPooled(void *poolHeader, uint32_t memSize);
void  ExecFreePooled(void *poolHeader, void *memory, uint32_t memSize);
void *CreatePool(uint32_t requirements, uint32_t puddleSize, uint32_t threshSize);
void  DeletePool(void *poolHeader);
void *AllocPooled(void *poolHeader, uint32_t memSize);
void  FreePooled(void *poolHeader, void *memory, uint32_t memSize);

/* Private Pool Header */
typedef struct MemPool {
	struct List puddles;      /* Doubly-linked list of active PoolChunk nodes */
	uint32_t    requirements; /* MEMF_* flags passed to CreatePool */
	uint32_t    puddleSize;   /* Kept for API compatibility */
	uint32_t    threshSize;   /* Kept for API compatibility */
} MemPool_t;

/* 32-byte aligned chunk header so payload starts on a 16-byte capability boundary */
typedef struct PoolChunk {
	struct Node node;         /* Exec doubly-linked list node (ln_Succ, ln_Pred, etc.) */
	size_t      allocSize;    /* Requested payload size */
	uintptr_t   _pad;         /* Ensures sizeof(PoolChunk_t) is a multiple of 16 bytes */
} PoolChunk_t;

_Static_assert((sizeof(PoolChunk_t) % 16) == 0, "PoolChunk_t must be 16-byte aligned for CHERI");


#endif
