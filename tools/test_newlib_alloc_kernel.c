/* Use the real candidate headers, Exec allocator, and replacement libc archive. */
#include <malloc.h>
#include <errno.h>
#include <stdint.h>
#include <string.h>
#include <exec/execbase.h>
#include <proto/exec.h>
extern void uart_puts(const char *);
#define CHECK(c) do { if (!(c)) { uart_puts("newlib check failed: " #c "\r\n"); return 0; } } while (0)
#define IMPOSSIBLE_SIZE ((size_t)EXEC_MEMORY_MAX_PAGES * EXEC_MEMORY_PAGE_SIZE + 1)
static int Same(const void *a,const void *b){return __builtin_cheri_equal_exact(a,b);}
int NewlibAllocSelfTest(void)
{
    struct _reent left={0},right={0};left._errno=31;right._errno=47;
    unsigned char *p=_malloc_r(&left,64);CHECK(p&&left._errno==31);
    CHECK(__builtin_cheri_tag_get(p));
    CHECK(!(__builtin_cheri_address_get(p)%_Alignof(max_align_t)));
    CHECK(!(__builtin_cheri_perms_get(p)&__CHERI_CAP_PERMISSION_PERMIT_EXECUTE__));
    CHECK(__builtin_cheri_length_get(p)>=64);
    memset(p,0x55,64);
    size_t capacity=_malloc_usable_size_r(&left,p);
    CHECK(capacity>64 && capacity-64<_Alignof(max_align_t));
    CHECK(Same(_realloc_r(&left,p,capacity),p));
    memset(p+64,0x33,capacity-64);
    CHECK(_realloc_r(&left,p,32)==p);
    CHECK(_realloc_r(&left,p,64)==p);
    CHECK(!_realloc_r(&left,p,IMPOSSIBLE_SIZE)&&left._errno==ENOMEM);
    CHECK(right._errno==47);
    for(unsigned i=0;i<64;i++)CHECK(p[i]==0x55);
    unsigned char *grown=_realloc_r(&right,p,128);CHECK(grown);
    for(unsigned i=0;i<64;i++)CHECK(grown[i]==0x55);
    _free_r(&left,grown);
    CHECK(!_calloc_r(&right,SIZE_MAX,2)&&right._errno==ENOMEM);
    CHECK(!_malloc_r(&left,SIZE_MAX));
    CHECK(!_memalign_r(&left,3,16)&&left._errno==EINVAL);
    CHECK(!_memalign_r(&left,0,16)&&left._errno==EINVAL);
    CHECK(!_pvalloc_r(&left,SIZE_MAX)&&left._errno==ENOMEM);
    p=_calloc_r(&left,7,19);CHECK(p);
    for(unsigned i=0;i<133;i++)CHECK(!p[i]);
    CHECK(!_realloc_r(&right,p,0));
    p=_malloc_r(&left,0);CHECK(p&&_malloc_usable_size_r(&left,p)>=1);_free_r(&right,p);
    p=_calloc_r(&left,0,SIZE_MAX);CHECK(p);_free_r(&right,p);
    p=_realloc_r(&left,NULL,73);CHECK(p);_free_r(&right,p);
    for(size_t alignment=1;alignment<=65536;alignment*=2){
        p=_memalign_r(&left,alignment,73);CHECK(p);
        CHECK(!(__builtin_cheri_address_get(p)&(alignment-1)));
        p[72]=0x7b;grown=_realloc_r(&right,p,8193);CHECK(grown&&grown[72]==0x7b);
        CHECK(!(__builtin_cheri_address_get(grown)&(alignment-1)));
        _free_r(&left,grown);
    }
    p=_valloc_r(&left,17);CHECK(p&&!(__builtin_cheri_address_get(p)&4095));_free_r(&right,p);
    p=_pvalloc_r(&left,4097);CHECK(p&&_malloc_usable_size_r(&right,p)==8192);_free_r(&left,p);
    _free_r(&left,NULL);CHECK(!_malloc_usable_size_r(&left,NULL));
    CHECK(!_malloc_trim_r(&left,0));
    /* Realloc must copy pointer values with their tags and bounds intact. */
    struct Payload {void *data;uintptr_t cap;} *object=_malloc_r(&left,sizeof(*object));
    CHECK(object);object->data=&right;object->cap=(uintptr_t)&left;
    object=_realloc_r(&right,object,4096);CHECK(object);
    CHECK(Same(object->data,&right)&&Same((void *)object->cap,&left));
    _free_r(&left,object);
    uart_puts("newlib Exec allocator ownership, alignment, failures and reentrancy passed\r\n");
    return 1;
}
int NewlibAllocStressTest(unsigned seed)
{
    struct _reent context={0};
    for(unsigned i=0;i<500;i++){
        size_t n=32+(i*37+seed)%4000,alignment=(size_t)16<<(i%7);
        unsigned char *p=_memalign_r(&context,alignment,n);CHECK(p);
        memset(p,(unsigned char)seed,n);
        void **slot=(void **)p;*slot=&context;
        unsigned char *q=_realloc_r(&context,p,n+200);CHECK(q);
        CHECK(Same(*(void **)q,&context));
        CHECK(!(__builtin_cheri_address_get(q)&(alignment-1)));
        for(size_t j=sizeof(void *);j<n;j++)CHECK(q[j]==(unsigned char)seed);
        context._errno=113;
        CHECK(!_malloc_r(&context,IMPOSSIBLE_SIZE)&&context._errno==ENOMEM);
        _free_r(&context,q);
    }
    uart_puts("newlib Exec allocator worker passed\r\n");
    return 1;
}
