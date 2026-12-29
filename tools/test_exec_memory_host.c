#include <pthread.h>
#include <stdio.h>
#include <time.h>
#include <assert.h>
#include "exec_memory_cases.h"
static pthread_mutex_t memory_mutex = PTHREAD_MUTEX_INITIALIZER;
/* One mutex per (region, size class), matching the kernel class locks. */
static pthread_mutex_t class_mutexes[EXEC_MEMORY_MAX_REGIONS][MEM_CLASS_COUNT];
static pthread_once_t class_once = PTHREAD_ONCE_INIT;
static void InitClassMutexes(void)
{
    for (unsigned r = 0; r < EXEC_MEMORY_MAX_REGIONS; ++r)
        for (unsigned c = 0; c < MEM_CLASS_COUNT; ++c)
            assert(!pthread_mutex_init(&class_mutexes[r][c], NULL));
}
static _Alignas(65536) unsigned char arena[20u * 1024u * 1024u];
static _Thread_local unsigned page_lock_count, class_lock_count;
uint64_t ExecMemoryEnter(void) { ++page_lock_count; assert(!pthread_mutex_lock(&memory_mutex)); return 0; }
uint64_t ExecMemoryClassEnter(ExecMemList_t *list, uint32_t class_index)
{
    ++class_lock_count;
    assert(!pthread_once(&class_once, InitClassMutexes));
    unsigned r = (unsigned)(list - ExecMemoryRegions);
    assert(r < EXEC_MEMORY_MAX_REGIONS && class_index < MEM_CLASS_COUNT);
    assert(!pthread_mutex_lock(&class_mutexes[r][class_index]));
    return 0;
}
void ExecMemoryClassLeave(ExecMemList_t *list, uint32_t class_index, uint64_t state)
{
    (void)state;
    unsigned r = (unsigned)(list - ExecMemoryRegions);
    assert(!pthread_mutex_unlock(&class_mutexes[r][class_index]));
}
static _Thread_local unsigned char *probe, expected_byte;
void ExecMemoryLeave(uint64_t state)
{
    (void)state;
    assert(!pthread_mutex_unlock(&memory_mutex));
    if (probe) {
        /* Simulate a competing caller immediately after unlocking, before
         * the slab or page run is scrubbed. The pages must remain reserved. */
        unsigned char *p = probe;
        probe = NULL;
        assert(*p == expected_byte);
        assert(!FreeVec(p));
        assert(!AllocAbs(32, p));
        assert(!AllocAbs(32, p + 3 * EXEC_MEMORY_PAGE_SIZE));
    }
}

static void TestReclaim(size_t bytes)
{
    unsigned char *p = AllocVec(bytes, MEMF_ANY);
    assert(p && MemAddress(p) % EXEC_MEMORY_PAGE_SIZE == 0);
    memset(p, 0xa5, 1024);
    expected_byte = bytes == 1024 ? 0 : 0xa5;
    probe = p;
    assert(FreeVec(p) && !probe);
    for (size_t i = 0; i < 4 * EXEC_MEMORY_PAGE_SIZE; ++i) assert(!p[i]);
    assert(AllocAbs(32, p) == p);
    assert(FreeMem(p, 32));
}
static void TestClassFastPath(void)
{
    /* Four-page slab. Verify all tail pages and a full-to-partial
     * transition without acquiring the global page lock. */
    void *slots[16];
    slots[0] = AllocVec(1024, MEMF_ANY);
    assert(slots[0]);
    unsigned before = page_lock_count;
    for (unsigned i = 1; i < 16; ++i) {
        slots[i] = AllocVec(1024, MEMF_ANY);
        assert(slots[i]);
    }
    for (unsigned i = 1; i < 16; ++i) {
        assert(FreeVec(slots[i]));
        assert(!FreeVec(slots[i]));
    }
    assert(page_lock_count == before);
    assert(FreeVec(slots[0]));
    assert(page_lock_count == before + 2);
}

static void TestCachedSlots(void)
{
    void *anchor = AllocVec(64, MEMF_ANY);
    assert(anchor);
    unsigned pages = page_lock_count, classes = class_lock_count;
    for (unsigned i = 0; i < 10000; ++i) {
        unsigned char *p = AllocMem(61, MEMF_ANY);
        assert(p && !p[0] && !p[60]);
        p[0] = p[60] = 123;
        assert(!FreeVec(p) && !FreeMem(p, 60));
        assert(FreeMem(p, 61) && !FreeMem(p, 61));
    }
    assert(page_lock_count == pages && class_lock_count == classes);
    assert(FreeVec(anchor));
}

/* Fill several slabs, then race two remote threads per slot including
 * both full-to-partial transitions and the final reclamation. */
static void *remote_slots[512];
static unsigned remote_wins[512];
static void *RemoteFree(void *arg)
{
    for (unsigned i = (uintptr_t)arg % 4; i < 512; i += 4)
        if (FreeVec(remote_slots[i]))
            __atomic_fetch_add(&remote_wins[i], 1, __ATOMIC_RELAXED);
    return NULL;
}
static void TestRemoteFrees(void)
{
    pthread_t workers[8];
    for (unsigned i = 0; i < 512; ++i) {
        remote_slots[i] = AllocVec(64, MEMF_ANY);
        assert(remote_slots[i]);
    }
    for (uintptr_t i = 0; i < 8; ++i)
        assert(!pthread_create(&workers[i], NULL, RemoteFree, (void *)i));
    for (unsigned i = 0; i < 8; ++i) assert(!pthread_join(workers[i], NULL));
    for (unsigned i = 0; i < 512; ++i) assert(remote_wins[i] == 1);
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

static void *BenchPairs(void *arg)
{
    for (unsigned i = 0; i < 100000; ++i) {
        unsigned char *p = AllocVec(64, MEMF_ANY);
        assert(p && !p[0]);
        *p = 1;
        assert(FreeVec(p));
    }
    return arg;
}

/* Keep one slot live to isolate steady-state throughput from page growth.
 * Run build/tests/test-exec-memory --bench. No timing threshold in CI. */
static void Benchmark(void)
{
    void *anchor = AllocVec(64, MEMF_ANY);
    assert(anchor);
    for (unsigned n = 1; n <= 8; n *= 8) {
        pthread_t threads[8];
        struct timespec start, end;
        clock_gettime(CLOCK_MONOTONIC, &start);
        for (unsigned i = 0; i < n; ++i)
            assert(!pthread_create(&threads[i], NULL, BenchPairs, NULL));
        for (unsigned i = 0; i < n; ++i) assert(!pthread_join(threads[i], NULL));
        clock_gettime(CLOCK_MONOTONIC, &end);
        double ns = (end.tv_sec - start.tv_sec) * 1e9 + end.tv_nsec - start.tv_nsec;
        printf("%u threads, %.1f ns per 64-byte allocation/free pair\n", n, ns / (n * 100000));
    }
    assert(FreeVec(anchor));
}

int main(int argc, char **argv)
{
    assert(ExecMemoryInit(arena, sizeof(arena)));
    if (argc == 2 && !strcmp(argv[1], "--bench")) {
        Benchmark();
        return 0;
    }
    assert(MemoryApiCases());
    size_t before = AvailMem(MEMF_ANY);
    TestRemoteFrees();
    TestCachedSlots();
    TestClassFastPath();
    TestReclaim(1024);
    TestReclaim(4 * EXEC_MEMORY_PAGE_SIZE);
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
