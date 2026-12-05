#include "memory_internal.h"
void *ExecMemoryAllocate(size_t bytes, uint32_t flags, uint8_t kind)
{
    if (!bytes || flags & ~MEM_ALLOC_FLAGS || bytes > EXEC_MEMORY_MAX_PAGES * (size_t)EXEC_MEMORY_PAGE_SIZE) return NULL;
    size_t bounded = MemRepresentable(bytes);
    if (bounded < bytes || bounded > EXEC_MEMORY_MAX_PAGES * (size_t)EXEC_MEMORY_PAGE_SIZE) return NULL;
    uint64_t state = ExecMemoryEnter();
    void *result = NULL;
    uint32_t initializing=MEM_INVALID_PAGE;
    for (ExecMemList_t *r = ExecMemoryLists; r && !result; r = r->next) {
        if (!ExecMemoryMatches(r, flags)) continue;
        if (bounded <= ExecMemoryClasses[MEM_CLASS_COUNT - 1]) {
            result = ExecSlabAllocate(r, bytes, bounded, kind);
            if (result) continue;
            /* Descriptor exhaustion or a region smaller than a slab must not
             * hide otherwise allocatable pages. Fall back to a page run. */
        }
        uint32_t pages = (bounded + EXEC_MEMORY_PAGE_SIZE - 1) / EXEC_MEMORY_PAGE_SIZE;
        uint32_t page = ExecMemoryClaimPages(r, pages, MemAlignmentMask(bounded), MEM_INVALID_PAGE);
        if (page == MEM_INVALID_PAGE) continue;
        result = ExecMemoryMapPhysical(r, page, pages, bounded);
        if (!result) { ExecMemoryReleasePages(page); continue; }
        ExecMemoryPages[page].state=MEM_PAGE_INITIALIZING;
        initializing=page;
        ExecMemoryPages[page].requested = bytes;
        ExecMemoryPages[page].bounded = bounded;
        ExecMemoryPages[page].kind = kind;
    }
    ExecMemoryLeave(state);
    if(initializing!=MEM_INVALID_PAGE){
        /* The run remains reserved and cannot be freed/reused while zeroing.
         * Do not hold the shared heap lock or disable IRQs for megabytes. */
        ExecMemoryZero(result,bounded);
        state=ExecMemoryEnter();
        ExecMemoryPages[initializing].state=MEM_PAGE_HEAD;
        ExecMemoryLeave(state);
    }
    return result;
}
int ExecMemoryFree(void *p, size_t bytes, uint8_t kind)
{
    if (!p) return 1;
    if (!MemTagged(p)) return 0;
    uint64_t state = ExecMemoryEnter(), address = MemAddress(p);
    ExecMemList_t *r = ExecMemoryFindRegion(address);
    int result = 0;
    if (!r) goto done;
    uint32_t page = (address - ExecMemoryBase) / EXEC_MEMORY_PAGE_SIZE;
    MemoryPage *meta = &ExecMemoryPages[page];
    if (meta->state == MEM_PAGE_TAIL) { page = meta->head; meta = &ExecMemoryPages[page]; }
    if (meta->state == MEM_PAGE_SLAB) {
        result = ExecSlabFree(r, page, p, bytes, kind);
    } else if (meta->state == MEM_PAGE_HEAD &&
        (meta->kind == kind || (kind == MEM_KIND_MEM && meta->kind == MEM_KIND_ABS)) &&
        (kind == MEM_KIND_VEC || meta->requested == bytes) &&
        address == ExecMemoryBase + (uint64_t)page * EXEC_MEMORY_PAGE_SIZE &&
        MemAllocationCap(p, meta->bounded)) {
        uint32_t count=meta->count;
        size_t span=(size_t)count*EXEC_MEMORY_PAGE_SIZE;
        void *whole=ExecMemoryMapPhysical(r,page,count,span);
        if(!whole)goto done;
        meta->state=MEM_PAGE_RECLAIMING;
        ExecMemoryLeave(state);
        ExecMemoryZero(whole,span);
        state=ExecMemoryEnter();
        ExecMemoryReleaseClearedPages(page);
        result = 1;
    }
done:
    ExecMemoryLeave(state);
    return result;
}
