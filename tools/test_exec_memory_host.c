#include <pthread.h>
#include <stdio.h>
#include <assert.h>
#include "exec_memory_cases.h"
static pthread_mutex_t memory_mutex = PTHREAD_MUTEX_INITIALIZER;
static _Alignas(65536) unsigned char arena[8u * 1024u * 1024u];
uint64_t ExecMemoryEnter(void) { assert(!pthread_mutex_lock(&memory_mutex)); return 0; }
void ExecMemoryLeave(uint64_t state) { (void)state; assert(!pthread_mutex_unlock(&memory_mutex)); }
static void *Worker(void *arg)
{ return (void *)(uintptr_t)!MemoryStressCases((uintptr_t)arg, 500); }
int main(void)
{
    assert(ExecMemoryInit(arena, sizeof(arena)));
    assert(MemoryApiCases());
    size_t before = AvailMem(MEMF_ANY);
    pthread_t workers[8];
    for (uintptr_t i = 0; i < 8; i++) assert(!pthread_create(&workers[i], NULL, Worker, (void *)(i+1)));
    for (size_t i = 0; i < 8; i++) { void *result; assert(!pthread_join(workers[i], &result)); assert(!result); }
    assert(AvailMem(MEMF_ANY) == before);
    puts("PASS: 8 concurrent threads, 48,000 allocations/frees, full reclamation");
}
