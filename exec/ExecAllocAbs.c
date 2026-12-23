/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */

#include "memory_internal.h"
void *ExecAllocAbs(size_t bytes, const void *location)
{
    if (!bytes || bytes > EXEC_MEMORY_MAX_PAGES * (size_t)EXEC_MEMORY_PAGE_SIZE) return NULL;
    size_t bounded = MemRepresentable(bytes);
    if (bounded < bytes || !MemCovers(location, bounded, EXEC_MEM_DATA_PERMS)) return NULL;
    uint64_t address = MemAddress(location);
    /* Physical reservations are page-granular; never silently change address. */
    if (address % EXEC_MEMORY_PAGE_SIZE || (address & ~MemAlignmentMask(bounded))) return NULL;
    uint64_t state = ExecMemoryEnter();
    ExecMemList_t *r = ExecMemoryFindRegion(address);
    void *result = NULL;
    uint32_t initializing=MEM_INVALID_PAGE;
    if (!r || bounded > r->bytes - (address - r->base)) goto done;
    uint32_t page = (address - ExecMemoryBase) / EXEC_MEMORY_PAGE_SIZE;
    uint32_t pages = (bounded + EXEC_MEMORY_PAGE_SIZE - 1) / EXEC_MEMORY_PAGE_SIZE;
    if (ExecMemoryClaimPages(r, pages, MemAlignmentMask(bounded), page) == MEM_INVALID_PAGE) goto done;
    result = ExecMemoryMapPhysical(r, page, pages, bounded);
    if (!result) { ExecMemoryReleasePages(page); goto done; }
    ExecMemoryPages[page].state=MEM_PAGE_INITIALIZING;
    initializing=page;
    ExecMemoryPages[page].requested = bytes;
    ExecMemoryPages[page].bounded = bounded;
    ExecMemoryPages[page].kind = MEM_KIND_ABS;
done:
    ExecMemoryLeave(state);
    if(initializing!=MEM_INVALID_PAGE){
        ExecMemoryZero(result,bounded);
        state=ExecMemoryEnter();ExecMemoryPages[initializing].state=MEM_PAGE_HEAD;ExecMemoryLeave(state);
    }
    return result;
}
