/* Browser realloc capacity, data preservation and allocation-failure regression. */
#include <assert.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <pthread.h>
#include <stdatomic.h>
static _Atomic size_t calls,live;
static size_t limit=SIZE_MAX;
void *BrowserTestAllocVec(size_t n){calls++;if(n>limit)return NULL;void *p=calloc(1,n);if(p)live++;return p;}
int BrowserTestFreeVec(void *p){assert(live);live--;free(p);return 1;}
void uart_puts(const char *s){fputs(s,stderr);}
#define BROWSER_ALLOCATOR_HOST_TEST
#define malloc BrowserMalloc
#define calloc BrowserCalloc
#define realloc BrowserRealloc
#define free BrowserFree
#define errno BrowserErrno
#include "../apps/browser/runtime.c"
#undef malloc
#undef calloc
#undef realloc
#undef free
static void *Worker(void *arg)
{
    size_t salt=(uintptr_t)arg;
    for(size_t i=0;i<1000;i++){
        size_t n=1+(i*37+salt*17)%CACHE_MAX;
        unsigned char *p=BrowserMalloc(n);assert(p);
        for(size_t j=0;j<n;j++)assert(!p[j]);
        memset(p,(unsigned char)salt,n);
        unsigned char *q=BrowserRealloc(p,n+40);assert(q&&q[0]==salt&&q[n-1]==salt);
        BrowserFree(q);
        if(i%127==0)Trim();
    }
    return NULL;
}
int main(void)
{
    unsigned char *p=BrowserMalloc(32);assert(p);memset(p,0xa5,32);
    size_t before=calls;
    assert(BrowserRealloc(p,16)==p&&calls==before);
    assert(BrowserRealloc(p,32)==p&&calls==before);
    p=BrowserRealloc(p,33);assert(p);for(size_t i=0;i<32;i++)assert(p[i]==0xa5);
    before=calls;assert(BrowserRealloc(p,16)==p&&calls==before);
    assert(BrowserRealloc(p,33)==p&&calls==before);memset(p,0x5a,33);
    limit=0;assert(!BrowserRealloc(p,100));for(size_t i=0;i<33;i++)assert(p[i]==0x5a);assert(live==1);
    limit=100+sizeof(Allocation);
    p=BrowserRealloc(p,100);assert(p);for(size_t i=0;i<33;i++)assert(p[i]==0x5a);
    before=calls;assert(!BrowserRealloc(p,SIZE_MAX)&&calls==before);
    assert(!BrowserRealloc(p,0));Trim();assert(!live);
    limit=SIZE_MAX;p=BrowserCalloc(4,8);assert(p);for(size_t i=0;i<32;i++)assert(!p[i]);BrowserFree(p);
    before=calls;assert(!BrowserCalloc(SIZE_MAX,2)&&calls==before);
    p=BrowserRealloc(NULL,16);assert(p);BrowserFree(p);BrowserFree(NULL);Trim();assert(!live);
    p=BrowserMalloc(16);assert(p);memset(p,0x55,16);BrowserFree(p);
    // Simulate a preempted producer with an unpublished slot.
    __atomic_fetch_or(&cached[0].occupied,2u,__ATOMIC_ACQUIRE);
    before=calls;
    unsigned char *q=BrowserMalloc(8);assert(q==p&&calls==before);
    for(size_t i=0;i<8;i++)assert(!q[i]);
    BrowserFree(q);
    unsigned char *other=BrowserMalloc(32);assert(other);BrowserFree(other);
    Trim();assert(!live);
    assert(cached[0].occupied==2 && !cached[0].ready);
    __atomic_fetch_and(&cached[0].occupied,~2u,__ATOMIC_RELEASE);
    void *blocks[CACHE_LIMIT+5];
    for(unsigned i=0;i<CACHE_LIMIT+5;i++){blocks[i]=BrowserMalloc(16);assert(blocks[i]);}
    for(unsigned i=0;i<CACHE_LIMIT+5;i++)BrowserFree(blocks[i]);
    assert(live<=CACHE_LIMIT);Trim();assert(!live);
    BrowserReallocStats start=BrowserReallocSnapshot();
    p=NULL;
    for(size_t n=1;n<=65536;n++){
        p=BrowserRealloc(p,n);assert(p);
        p[n-1]=(unsigned char)n;
    }
    for(size_t i=0;i<65536;i++)assert(p[i]==(unsigned char)(i+1));
    BrowserReallocStats end=BrowserReallocSnapshot();
    assert(end.calls-start.calls==65536);
    assert(end.moves-start.moves<32&&end.copied-start.copied<3*65536);
    printf("Incremental growth: %u calls, %u moves, %u bytes copied\n",
           end.calls-start.calls,end.moves-start.moves,end.copied-start.copied);
    BrowserFree(p);Trim();assert(!live);
    p=BrowserMalloc(4096);assert(p);p[4095]=42;
    limit=4097+sizeof(Allocation);
    q=BrowserRealloc(p,4097);assert(q&&q[4095]==42);
    limit=SIZE_MAX;BrowserFree(q);Trim();assert(!live);
    pthread_t threads[8];
    for(uintptr_t i=0;i<8;i++)assert(!pthread_create(&threads[i],NULL,Worker,(void *)(i+1)));
    for(unsigned i=0;i<8;i++)assert(!pthread_join(threads[i],NULL));
    Trim();assert(!live);
    puts("PASS: allocator reuse, bounded cache, zeroing, failures, overflow and 8 concurrent workers");
}
