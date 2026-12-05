/* Host-side allocator regression tests; CHERI tags are exercised by QEMU. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "lvgl.h"
void *lv_memcpy(void *dst, const void *src, size_t n) { return memcpy(dst, src, n); }
static size_t available=8*1024*1024;
static int fail_next;
typedef struct __attribute__((aligned(16))) TestVec {size_t bytes;} TestVec;
void *WBTestAlloc(size_t bytes)
{
    if(fail_next||bytes>available)return NULL;
    TestVec *p=malloc(sizeof(*p)+bytes);if(!p)return NULL;
    p->bytes=bytes;available-=bytes;return p+1;
}
void WBTestFree(void *ptr){TestVec *p=(TestVec *)ptr-1;available+=p->bytes;free(p);}
size_t WBTestAvailable(void){return available;}
int main(void)
{
    lv_mem_init();
    assert(lv_mem_test_core() == LV_RESULT_OK);
    lv_mem_monitor_t initial = {0};
    lv_mem_monitor_core(&initial);
    void *a = lv_malloc_core(17), *b = lv_malloc_core(65), *c = lv_malloc_core(32);
    assert(a && b && c && ((uintptr_t)a % 16) == 0 && ((uintptr_t)b % 16) == 0);
    memset(a, 0xa5, 17);
    void *grown = lv_realloc_core(a, 1024);
    assert(grown);
    for (size_t i = 0; i < 17; i++) assert(((unsigned char *)grown)[i] == 0xa5);
    assert(lv_realloc_core(grown, 8) == grown);
    assert(lv_realloc_core(grown, SIZE_MAX) == NULL);
    assert(((unsigned char *)grown)[0] == 0xa5); /* Failed realloc keeps ownership. */
    lv_free_core(b);
    lv_free_core(c);
    lv_free_core(grown);
    lv_mem_monitor_t after = {0};
    lv_mem_monitor_core(&after);
    assert(after.free_cnt == 1 && after.free_size == initial.free_size);
    void *whole=lv_malloc_core(2*1024*1024);assert(whole);
    fail_next=1;assert(!lv_malloc_core(16));fail_next=0;
    lv_free_core(whole);
    for (int round = 0; round < 100; round++) {
        void *blocks[64];
        for (size_t i = 0; i < 64; i++) { blocks[i] = lv_malloc_core(i * 7 + 1); assert(blocks[i]); }
        for (size_t i = 0; i < 64; i += 2) lv_free_core(blocks[i]);
        for (size_t i = 1; i < 64; i += 2) lv_free_core(blocks[i]);
        assert(lv_mem_test_core() == LV_RESULT_OK);
    }
    puts("PASS: allocator alignment, realloc/copy/failure, Exec allocation failure, large allocations, repeated reuse");
}
