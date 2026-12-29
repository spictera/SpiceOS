/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */

#include "memory_internal.h"
int ExecAddMemList(ExecMemList_t *handle)
{
    uint64_t state = ExecMemoryEnter();
    ExecMemList_t *r = ExecMemoryResolveList(handle);
    if (!r || r->attached) { ExecMemoryLeave(state); return 0; }
    for (uint32_t p = r->first_page; p < r->first_page + r->pages; p++) {
        if (ExecMemoryPages[p].state != MEM_PAGE_OFFLINE) { ExecMemoryLeave(state); return 0; }
    }
    for (uint32_t p = r->first_page; p < r->first_page + r->pages; p++)
        ExecMemoryResetPage(&ExecMemoryPages[p], MEM_PAGE_FREE, 0, 0);
    ExecMemList_t **link = &ExecMemoryLists;
    while (*link && (*link)->priority >= r->priority) link = &(*link)->next;
    r->next = *link;
    *link = r;
    r->attached = 1;
    ExecMemoryPublishRegions();
    ExecMemoryLeave(state);
    return 1;
}
