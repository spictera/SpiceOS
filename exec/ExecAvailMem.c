/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */

#include "memory_internal.h"
size_t ExecAvailMem(uint32_t flags)
{
    if (flags & ~(MEM_SELECTOR | MEMF_TOTAL | MEMF_LARGEST) ||
        (flags & (MEMF_TOTAL | MEMF_LARGEST)) == (MEMF_TOTAL | MEMF_LARGEST)) return 0;
    uint64_t state = ExecMemoryEnter();
    size_t available = 0;
    for (const ExecMemList_t *r = ExecMemoryLists; r; r = r->next) {
        if (!ExecMemoryMatches(r, flags)) continue;
        if (flags & MEMF_TOTAL) available += r->bytes;
        else if (flags & MEMF_LARGEST) {
            size_t pages = ExecMemoryLargestPages(r), slabs = ExecSlabAvailable(r, 1);
            if (pages > available) available = pages;
            if (slabs > available) available = slabs;
        } else available += ExecMemoryFreePages(r) + ExecSlabAvailable(r, 0);
    }
    ExecMemoryLeave(state);
    return available;
}
