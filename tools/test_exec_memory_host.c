#include <pthread.h>
#include <stdio.h>
#include <assert.h>
#include "exec_memory_cases.h"
static pthread_mutex_t memory_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t class_mutex = PTHREAD_MUTEX_INITIALIZER;
static _Alignas(65536) unsigned char arena[20u * 1024u * 1024u];
uint64_t ExecMemoryEnter(void) { assert(!pthread_mutex_lock(&memory_mutex)); return 0; }
uint64_t ExecMemoryClassEnter(ExecMemList_t *list, uint32_t class_index)
{
    (void)list; (void)class_index;
    assert(!pthread_mutex_lock(&class_mutex));
    return 0;
}
void ExecMemoryClassLeave(ExecMemList_t *list, uint32_t class_index, uint64_t state)
{
    (void)list; (void)class_index; (void)state;
    assert(!pthread_mutex_unlock(&class_mutex));
}
static _Thread_local unsigned char *probe;
void ExecMemoryLeave(uint64_t state)
{
    (void)state;
    assert(!pthread_mutex_unlock(&memory_mutex));
    if (probe) {
        /* Simulate a competing caller immediately after unlocking, before
         * the last slot is scrubbed. The pages must remain reserved. */
        unsigned char *p = probe;
        probe = NULL;
        assert(*p == 0xa5);
        assert(!FreeVec(p));
        assert(!AllocAbs(32, p));
        assert(!AllocAbs(32, p + 3 * EXEC_MEMORY_PAGE_SIZE));
    }
}

static void TestSlabReclaim(void)
{
    unsigned char *p = AllocVec(1024, MEMF_ANY);
    assert(p && MemAddress(p) % EXEC_MEMORY_PAGE_SIZE == 0);
    memset(p, 0xa5, 1024);
    probe = p;
    assert(FreeVec(p) && !probe);
    for (size_t i = 0; i < 4 * EXEC_MEMORY_PAGE_SIZE; ++i) assert(!p[i]);
    assert(AllocAbs(32, p) == p);
    assert(FreeMem(p, 32));
}
static void *Worker(void *arg)
{ return (void *)(uintptr_t)!MemoryStressCases((uintptr_t)arg, 500); }

static void TestSlabReuse(size_t bytes)
{
    unsigned char *slots[256];
    size_t count = EXEC_MEMORY_PAGE_SIZE / bytes;
    for (size_t i = 0; i < count; ++i) {
        slots[i] = AllocVec(bytes, MEMF_ANY);
        assert(slots[i]);
        slots[i][0] = 0xa5;
    }
    /* Leave exactly one hole, including both sides of word boundaries. */
    for (size_t i = count; i-- > 0;) {
        assert(FreeVec(slots[i]));
        unsigned char *p = AllocVec(bytes, MEMF_ANY);
        assert(p == slots[i] && !p[0]);
        p[0] = 0xa5;
    }
    for (size_t i = 0; i < count; ++i) {
        assert(slots[i][0] == 0xa5);
        assert(FreeVec(slots[i]));
    }
}
static void TestDescriptorReuse(void)
{
    /* 4096 full slabs of 16 slots each. A new small request must fall
     * back to a page until one of these descriptors is released. */
    enum { perSlab = EXEC_MEMORY_PAGE_SIZE / 256, count = 4096 * perSlab };
    static void *slots[count];
    for (size_t i = 0; i < count; ++i) {
        slots[i] = AllocVec(256, MEMF_ANY);
        assert(slots[i]);
    }
    size_t before = AvailMem(MEMF_ANY);
    void *p = AllocVec(16, MEMF_ANY);
    assert(p && before - AvailMem(MEMF_ANY) == EXEC_MEMORY_PAGE_SIZE);
    assert(FreeVec(p));
    for (size_t i = 0; i < perSlab; ++i) assert(FreeVec(slots[i]));
    before = AvailMem(MEMF_ANY);
    p = AllocVec(16, MEMF_ANY);
    assert(p && before - AvailMem(MEMF_ANY) == 16);
    assert(FreeVec(p));
    for (size_t i = perSlab; i < count; ++i) assert(FreeVec(slots[i]));
}

int main(void)
{
    assert(ExecMemoryInit(arena, sizeof(arena)));
    assert(MemoryApiCases());
    size_t before = AvailMem(MEMF_ANY);
    TestSlabReclaim();
    TestSlabReuse(16);
    TestSlabReuse(48);
    TestDescriptorReuse();
    assert(AvailMem(MEMF_ANY) == before);
    pthread_t workers[8];
    for (uintptr_t i = 0; i < 8; i++) assert(!pthread_create(&workers[i], NULL, Worker, (void *)(i+1)));
    for (size_t i = 0; i < 8; i++) { void *result; assert(!pthread_join(workers[i], &result)); assert(!result); }
    assert(AvailMem(MEMF_ANY) == before);
    puts("PASS: 8 concurrent threads, 48,000 allocations/frees, full reclamation");
}
