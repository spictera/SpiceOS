#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include "newlib_alloc_host_context.h"
#include "../libc/newlib/exec_alloc.h"
static _Atomic size_t calls,live;
static size_t limit=SIZE_MAX;
void *SpiceOSNewlibAllocVec(size_t n)
{
    calls++;
    if(n>limit)return NULL;
    void *p=NULL;if(posix_memalign(&p,16,n))return NULL;
    memset(p,0xa5,n);live++;return p; /* calloc must clear even a dirty backend */
}
void SpiceOSNewlibFreeVec(void *p){assert(p&&live);live--;free(p);}
static void *Worker(void *arg)
{
    uintptr_t seed=(uintptr_t)arg;
    struct _reent context={0};
    for(unsigned i=0;i<1000;i++){
        size_t n=1+(i*37+seed)%5000,align=(size_t)16<<(i%9);
        unsigned char *p=_memalign_r(&context,align,n);assert(p);
        assert(!((uintptr_t)p&(align-1)));memset(p,(unsigned char)seed,n);
        unsigned char *q=_realloc_r(&context,p,n+500);assert(q);
        assert(!((uintptr_t)q&(align-1)));
        for(size_t j=0;j<n;j++)assert(q[j]==seed);
        _free_r(&context,q);
    }
    return NULL;
}
int main(void)
{
    struct _reent a={31},b={47};
    unsigned char *p=_malloc_r(&a,64);assert(p&&a._errno==31);
    assert(!((uintptr_t)p%_Alignof(max_align_t)));memset(p,0x55,64);
    size_t before=calls;
    size_t capacity=_malloc_usable_size_r(&a,p);
    assert(capacity>64 && capacity-64<_Alignof(max_align_t));
    assert(_realloc_r(&b,p,capacity)==p && calls==before);
    memset(p+64,0x33,capacity-64);
    assert(_realloc_r(&b,p,32)==p&&calls==before);
    assert(_realloc_r(&b,p,64)==p&&calls==before);
    limit=0;
    assert(!_realloc_r(&a,p,128)&&a._errno==ENOMEM&&b._errno==47);
    for(unsigned i=0;i<64;i++)assert(p[i]==0x55);
    limit=SIZE_MAX;
    p=_realloc_r(&a,p,128);assert(p);
    for(unsigned i=0;i<64;i++)assert(p[i]==0x55);
    _free_r(&b,p);assert(!live); /* Ownership belongs to this heap, not to a context. */
    before=calls;
    assert(!_calloc_r(&b,SIZE_MAX,2)&&calls==before&&b._errno==ENOMEM);
    assert(!_malloc_r(&a,SIZE_MAX)&&calls==before);
    assert(!_memalign_r(&a,3,8)&&a._errno==EINVAL&&calls==before);
    assert(!_memalign_r(&a,0,8)&&a._errno==EINVAL);
    assert(!_pvalloc_r(&a,SIZE_MAX)&&calls==before);
    p=_calloc_r(&a,7,19);assert(p);
    for(unsigned i=0;i<133;i++)assert(!p[i]);
    assert(!_realloc_r(&b,p,0)&&!live);
    p=_malloc_r(&a,0);assert(p&&_malloc_usable_size_r(&a,p)>=1);_free_r(&a,p);
    p=_calloc_r(&a,0,SIZE_MAX);assert(p);_free_r(&a,p);
    p=_realloc_r(&a,NULL,73);assert(p);_free_r(&a,p);
    p=_valloc_r(&a,17);assert(p&&!((uintptr_t)p&4095));_free_r(&a,p);
    p=_pvalloc_r(&a,4097);assert(p&&_malloc_usable_size_r(&a,p)==8192);_free_r(&a,p);
    _free_r(&a,NULL);assert(!_malloc_usable_size_r(&a,NULL));
    pthread_t workers[8];
    for(uintptr_t i=0;i<8;i++)assert(!pthread_create(&workers[i],NULL,Worker,(void *)(i+1)));
    for(unsigned i=0;i<8;i++)assert(!pthread_join(workers[i],NULL));
    assert(!live);
    puts("PASS: newlib allocation alignment, dirty-backend calloc, failures, ownership, overflow and 8 workers");
}
