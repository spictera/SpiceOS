/* Native tests against the patched candidate's setjmp header/implementation. */
#define _GNU_SOURCE
#include <stdlib.h>
#include <setjmp.h>
#include <stddef.h>
#include <stdint.h>
#include <stdarg.h>
#include <string.h>
#include <exec/execbase.h>
#include <proto/exec.h>
extern int NewlibJumpFpProbe(jmp_buf,const uint64_t *,uint64_t *);
extern void *NewlibMemcpy(void *,const void *,size_t);
extern void *NewlibMemmove(void *,const void *,size_t);
extern int NewlibAllocSelfTest(void);
extern int NewlibLocksSelfTest(void);
extern int NewlibWaitWordSelfTest(void);
extern int NewlibContextSelfTest(void);
extern int NewlibApplicationSelfTest(void);
extern void uart_puts(const char *);
extern int NewlibJumpRegisterProbe(jmp_buf, void *const *, void **);
#define CHECK(c) do { if (!(c)) { uart_puts("newlib check failed: " #c "\r\n"); return 0; } } while (0)
static void Marker(void) {}
static int Same(const void *a,const void *b)
{ return __builtin_cheri_equal_exact(a,b); }
static int CheckVarargs(unsigned count,...)
{
    va_list args;va_start(args,count);
    int ok=va_arg(args,int)==17;
    void *p=va_arg(args,void *);
    uintptr_t cap=va_arg(args,uintptr_t);
    long value=va_arg(args,long);
    void (*function)(void)=va_arg(args,void (*)(void));
    ok=ok&&Same(p,(void *)cap)&&value==-1234&&Same((void *)function,(void *)Marker);
    va_end(args);return ok;
}
static int ZeroJump(void)
{
    jmp_buf env;
    int value=setjmp(env);
    if(!value)longjmp(env,0);
    return value==1;
}
static int NestedJump(void)
{
    jmp_buf outer,inner;
    int value=setjmp(outer);
    if(!value){int nested=setjmp(inner);if(!nested)longjmp(inner,-7);if(nested!=-7)return 0;longjmp(outer,19);}
    return value==19;
}
/* Exercise insertion, partition, duplicate-pivot and vector-swap paths. */
struct SortObject { void *data; void (*code)(void); uintptr_t integer; unsigned key; };
static int SortCompare(const void *left, const void *right)
{
    const struct SortObject *a=left,*b=right;
    return (a->key>b->key)-(a->key<b->key);
}
static int SortContextCompare(const void *a,const void *b,void *context)
{ return SortCompare(a,b)*(*(int *)context); }
static int SortBsdCompare(void *context,const void *a,const void *b)
{ return SortContextCompare(a,b,context); }
extern void __bsd_qsort_r(void *,size_t,size_t,void *,int (*)(void *,const void *,const void *));
static int SortBytes(const void *a,const void *b)
{ return (*(const unsigned char *)a>*(const unsigned char *)b)-(*(const unsigned char *)a<*(const unsigned char *)b); }
static int CheckSorting(void *const *pointers)
{
    struct SortObject objects[97];
    const unsigned counts[]={0,1,2,6,7,8,41,97};
    int direction=1;
    for(unsigned variant=0;variant<3;variant++)
    for(unsigned pattern=0;pattern<4;pattern++)
    for(unsigned test=0;test<sizeof(counts)/sizeof(counts[0]);test++) {
        unsigned n=counts[test];
        for(unsigned i=0;i<n;i++) {
            unsigned key=pattern==0?n-i:pattern==1?i:pattern==2?(i*37)%97:i%3;
            objects[i]=(struct SortObject){pointers[key%12],Marker,(uintptr_t)pointers[(key+1)%12],key};
        }
        if(variant==0)qsort(objects,n,sizeof(*objects),SortCompare);
        else if(variant==1)qsort_r(objects,n,sizeof(*objects),SortContextCompare,&direction);
        else __bsd_qsort_r(objects,n,sizeof(*objects),&direction,SortBsdCompare);
        for(unsigned i=0;i<n;i++) {
            unsigned key=objects[i].key;
            CHECK(!i||objects[i-1].key<=key);
            CHECK(Same(objects[i].data,pointers[key%12]));
            CHECK(Same((void *)objects[i].code,(void *)Marker));
            CHECK(Same((void *)objects[i].integer,pointers[(key+1)%12]));
        }
    }
    /* Odd element sizes and unaligned byte objects retain the fallback. */
    unsigned char bytes[1+33*3];
    bytes[0]=0xa5;
    for(unsigned i=0;i<33;i++)for(unsigned j=0;j<3;j++)bytes[1+i*3+j]=32-i;
    qsort(bytes+1,33,3,SortBytes);
    CHECK(bytes[0]==0xa5);
    for(unsigned i=0;i<33;i++)for(unsigned j=0;j<3;j++)CHECK(bytes[1+i*3+j]==i);
    uart_puts("newlib capability-preserving qsort and qsort_r passed\r\n");
    return 1;
}
int NewlibRuntimeSelfTest(void)
{
    unsigned char *allocation=AllocVec(512,MEMF_CLEAR);
    CHECK(allocation);
    void *expected[12],*observed[12];jmp_buf env;
    for(unsigned i=0;i<12;i++){
        expected[i]=__builtin_cheri_bounds_set_exact(allocation+i*16,16);
        CHECK(__builtin_cheri_tag_get(expected[i]));
    }
    CHECK(NewlibJumpRegisterProbe(env,expected,observed)==42);
    for(unsigned i=0;i<12;i++)CHECK(Same(expected[i],observed[i]));
    CHECK(ZeroJump()&&NestedJump());
    uint64_t fp[13],fp_after[13],previous,mask=0x6000;
    for(unsigned i=0;i<12;i++)fp[i]=0x3ff0000000000000ULL+i;
    fp[12]=0x40; /* non-default rounding mode, restored with the registers */
    __asm__ volatile("csrrs %0,mstatus,%1":"=r"(previous):"r"(mask):"memory");
    int fp_result=NewlibJumpFpProbe(env,fp,fp_after);
    __asm__ volatile("csrc mstatus,%0\n\tcsrs mstatus,%1"::"r"(mask),"r"(previous&mask):"memory");
    CHECK(fp_result==43);
    for(unsigned i=0;i<13;i++)CHECK(fp[i]==fp_after[i]);
    CHECK(CheckVarargs(5,17,expected[3],(uintptr_t)expected[3],-1234L,Marker));
    /* Copy pointer-bearing objects, including the integer capability type. */
    struct Payload {void *data;void (*code)(void);uintptr_t integer;uint64_t number;};
    struct Payload source={expected[4],Marker,(uintptr_t)expected[5],0x12345678},copy;
    NewlibMemcpy(&copy,&source,sizeof(source));
    CHECK(Same(copy.data,source.data)&&Same((void *)copy.code,(void *)source.code));
    CHECK(Same((void *)copy.integer,(void *)source.integer)&&copy.number==source.number);
    struct Payload overlap[3]={source,{0},{0}};
    NewlibMemmove(overlap+1,overlap,2*sizeof(source));
    CHECK(Same(overlap[1].data,source.data)&&Same((void *)overlap[1].integer,(void *)source.integer));
    NewlibMemmove(overlap,overlap+1,2*sizeof(source));
    CHECK(Same(overlap[0].data,source.data));
    CHECK(CheckSorting(expected));
    CHECK(FreeVec(allocation));
    CHECK(NewlibAllocSelfTest());
    CHECK(NewlibContextSelfTest());
    CHECK(NewlibLocksSelfTest());
    CHECK(NewlibWaitWordSelfTest());
    CHECK(NewlibApplicationSelfTest());
    uart_puts("newlib capability jumps, mixed varargs and object copies passed\r\n");
    return 1;
}
