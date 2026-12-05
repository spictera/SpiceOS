/* GUI allocator backed by Exec. CSS pages can contain many independent boxes;
 * keep headers aligned and retain the allocation capability for free/realloc. */
#include "lvgl.h"
#ifdef WB_LVGL_MEMORY_HOST_TEST
extern void *WBTestAlloc(size_t);
extern void WBTestFree(void *);
extern size_t WBTestAvailable(void);
#define AllocVec(n,flags) WBTestAlloc(n)
#define FreeVec(p) WBTestFree(p)
#define AvailMem(flags) WBTestAvailable()
#define MEMF_ANY 0
#define MEMF_LARGEST 0
#else
#include <exec/execbase.h>
#include <proto/exec.h>
#include <exec/memory.h>
#endif
#include <stdint.h>
typedef struct __attribute__((aligned(16))) Block { size_t size; } Block;
static size_t used,blocks;
void lv_mem_init(void){used=blocks=0;}
void lv_mem_deinit(void){}
lv_mem_pool_t lv_mem_add_pool(void *p,size_t n){(void)p;(void)n;return NULL;}
void lv_mem_remove_pool(lv_mem_pool_t p){(void)p;}
void *lv_malloc_core(size_t n)
{
    if(n>SIZE_MAX-sizeof(Block))return NULL;
    Block *b=AllocVec(n+sizeof(*b),MEMF_ANY);if(!b)return NULL;
    b->size=n;used+=n;blocks++;return b+1;
}
void lv_free_core(void *p)
{if(p){Block *b=(Block *)p-1;used-=b->size;blocks--;FreeVec(b);}}
void *lv_realloc_core(void *p,size_t n)
{
    if(!p)return lv_malloc_core(n);
    if(!n){lv_free_core(p);return NULL;}
    Block *b=(Block *)p-1;if(n<=b->size)return p;
    void *q=lv_malloc_core(n);if(q){lv_memcpy(q,p,b->size);lv_free_core(p);}return q;
}
void lv_mem_monitor_core(lv_mem_monitor_t *m)
{
    size_t available=AvailMem(MEMF_ANY);m->total_size=used+available;m->free_size=available;
    m->free_biggest_size=AvailMem(MEMF_LARGEST);m->used_cnt=blocks;m->free_cnt=available?1:0;
    m->used_pct=m->total_size?used*100/m->total_size:0;
}
lv_result_t lv_mem_test_core(void){return LV_RESULT_OK;}
