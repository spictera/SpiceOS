#define _GNU_SOURCE
#include <spiceos/exec_pthread.h>
#include <exec/execbase.h>
#include <proto/exec.h>
#include <errno.h>
#include <stdint.h>
#include <stdlib.h>
#include <stdio.h>
#define CHECK(c) do{if(!(c)){printf("newlib check failed: pthread keys/once %s\n",#c);return 0;}}while(0)
static unsigned failed,deleted_calls;
static pthread_key_t key,bound_key,repeat_key,deleted_key,plain_key,replacement;
static uint32_t ready,release_values;
struct Argument {
    void *self_cap,*payload;
    pthread_t self;
    pthread_key_t created_key;
    unsigned calls,repeat_calls,created_calls,explicit_exit;
};
static void Fail(void){__atomic_store_n(&failed,1,__ATOMIC_RELEASE);}
static void CreatedDestructor(void *value)
{
    struct Argument *args=value;
    if(pthread_getspecific(args->created_key) || pthread_self()!=args->self || errno!=612 ||
       pthread_key_delete(args->created_key) || pthread_setspecific(args->created_key,value)!=EINVAL)Fail();
    args->created_calls++;
}
static void ValueDestructor(void *value)
{
    struct Argument *args=value;
    if(!__builtin_cheri_equal_exact(value,args->self_cap) || pthread_getspecific(key) ||
       pthread_self()!=args->self || errno!=612)Fail();
    void *allocation=malloc(27);if(!allocation)Fail();free(allocation);
    args->calls++;
    if(args->calls==1){
        if(pthread_setspecific(key,value) || pthread_key_create(&args->created_key,CreatedDestructor) ||
           pthread_setspecific(args->created_key,value))Fail();
    }
}
static void RepeatDestructor(void *value)
{
    struct Argument *args=value;
    if(pthread_getspecific(repeat_key) || pthread_setspecific(repeat_key,value))Fail();
    args->repeat_calls++;
}
static unsigned bound_calls[6];
static void BoundDestructor(void *value)
{
    if(!__builtin_cheri_tag_get(value) || __builtin_cheri_length_get(value)!=sizeof(uint32_t)){
        Fail();return;
    }
    uint32_t index=*(const uint32_t *)value;
    if(index<1 || index>6){Fail();return;}
    __atomic_add_fetch(&bound_calls[index-1],1,__ATOMIC_RELAXED);
}
static void DeletedDestructor(void *value){(void)value;__atomic_add_fetch(&deleted_calls,1,__ATOMIC_RELAXED);}
static void *ValuesWorker(void *value)
{
    struct Argument *args=value;args->self=pthread_self();
    if(pthread_getspecific(key) || pthread_getspecific(bound_key) ||
       pthread_setspecific(key,value) || pthread_setspecific(bound_key,args->payload) ||
       pthread_setspecific(repeat_key,value) || pthread_setspecific(deleted_key,value) ||
       pthread_setspecific(plain_key,value) || pthread_setspecific(plain_key,NULL) ||
       pthread_getspecific(plain_key) || pthread_setspecific(plain_key,value) ||
       !__builtin_cheri_equal_exact(pthread_getspecific(key),value) ||
       !__builtin_cheri_equal_exact(pthread_getspecific(bound_key),args->payload))Fail();
    errno=612;
    __atomic_add_fetch(&ready,1,__ATOMIC_RELEASE);WakeWord(&ready,~0u);
    while(!__atomic_load_n(&release_values,__ATOMIC_ACQUIRE))WaitWord(&release_values,0);
    if(pthread_getspecific(deleted_key) || pthread_getspecific(replacement))Fail();
    if(args->explicit_exit)pthread_exit(args->payload);
    return args->payload;
}
static pthread_once_t once=PTHREAD_ONCE_INIT,nested=PTHREAD_ONCE_INIT;
static uint32_t once_attempts,entered,release_once;
static unsigned initialized,nested_initialized;
static void *published,*expected;
static void NestedInitialize(void){nested_initialized++;}
static void MustNotRun(void){Fail();}
static void Initialize(void)
{
    __atomic_add_fetch(&initialized,1,__ATOMIC_RELAXED);
    if(pthread_once(&once,MustNotRun)!=EDEADLK || pthread_once(&nested,NestedInitialize))Fail();
    __atomic_store_n(&entered,1,__ATOMIC_RELEASE);WakeWord(&entered,~0u);
    while(!__atomic_load_n(&release_once,__ATOMIC_ACQUIRE))WaitWord(&release_once,0);
    published=expected;
}
static void *OnceWorker(void *unused)
{
    (void)unused;
    __atomic_add_fetch(&once_attempts,1,__ATOMIC_RELEASE);WakeWord(&once_attempts,~0u);
    if(pthread_once(&once,Initialize) || !__builtin_cheri_equal_exact(published,expected))Fail();
    return published;
}
static pthread_once_t abort_outer=PTHREAD_ONCE_INIT,abort_inner=PTHREAD_ONCE_INIT;
static uint32_t abort_attempts,abort_entered,release_abort;
static unsigned outer_count,inner_count,after_abort;
static void InnerAbort(void)
{
    if(__atomic_add_fetch(&inner_count,1,__ATOMIC_RELAXED)==1){
        __atomic_store_n(&abort_entered,1,__ATOMIC_RELEASE);WakeWord(&abort_entered,~0u);
        while(!__atomic_load_n(&release_abort,__ATOMIC_ACQUIRE))WaitWord(&release_abort,0);
        pthread_exit(expected);
    }
}
static void OuterAbort(void)
{
    __atomic_add_fetch(&outer_count,1,__ATOMIC_RELAXED);
    if(pthread_once(&abort_inner,InnerAbort))Fail();
}
static void *AbortWorker(void *unused)
{
    (void)unused;
    __atomic_add_fetch(&abort_attempts,1,__ATOMIC_RELEASE);WakeWord(&abort_attempts,~0u);
    if(pthread_once(&abort_outer,OuterAbort))Fail();
    __atomic_add_fetch(&after_abort,1,__ATOMIC_RELAXED);
    return expected;
}
static int Await(uint32_t *word,uint32_t count)
{
    for(;;){uint32_t observed=__atomic_load_n(word,__ATOMIC_ACQUIRE);
        if(observed==count)return 1;
        if(WaitWord(word,observed)<0)return 0;
    }
}
int NewlibThreadKeysSelfTest(void)
{
    CHECK(pthread_key_create(NULL,NULL)==EINVAL);
    CHECK(pthread_key_delete(0)==EINVAL && !pthread_getspecific(0));
    CHECK(pthread_setspecific(0,NULL)==EINVAL);
    CHECK(!pthread_key_create(&key,ValueDestructor));
    CHECK(!pthread_key_create(&bound_key,BoundDestructor));
    CHECK(!pthread_key_create(&repeat_key,RepeatDestructor));
    CHECK(!pthread_key_create(&deleted_key,DeletedDestructor));
    CHECK(!pthread_key_create(&plain_key,NULL));
    unsigned parent_value=91;
    CHECK(!pthread_setspecific(key,&parent_value));
    uint32_t payloads[6]={1,2,3,4,5,6};
    struct Argument args[6]={0};pthread_t workers[6];
    for(unsigned i=0;i<6;i++){
        args[i].self_cap=__builtin_cheri_bounds_set_exact(&args[i],sizeof(args[i]));
        args[i].payload=__builtin_cheri_bounds_set_exact(&payloads[i],sizeof(payloads[i]));
        args[i].payload=__builtin_cheri_perms_and(args[i].payload,
            __CHERI_CAP_PERMISSION_GLOBAL__|__CHERI_CAP_PERMISSION_PERMIT_LOAD__);
        args[i].explicit_exit=i&1;
        CHECK(!pthread_create(&workers[i],NULL,ValuesWorker,args[i].self_cap));
    }
    CHECK(Await(&ready,6));
    CHECK(!pthread_key_delete(deleted_key));
    CHECK(!pthread_key_create(&replacement,NULL) && replacement!=deleted_key);
    __atomic_store_n(&release_values,1,__ATOMIC_RELEASE);WakeWord(&release_values,~0u);
    for(unsigned i=0;i<6;i++){
        void *result=NULL;CHECK(!pthread_join(workers[i],&result));
        CHECK(__builtin_cheri_equal_exact(result,args[i].payload));
        CHECK(args[i].calls==2 && args[i].created_calls==1 && args[i].repeat_calls==PTHREAD_DESTRUCTOR_ITERATIONS);
        CHECK(bound_calls[i]==1);
    }
    CHECK(!failed && !deleted_calls && pthread_getspecific(key)==&parent_value);
    CHECK(!pthread_setspecific(key,NULL) && !pthread_getspecific(key));
    CHECK(!pthread_key_delete(key) && !pthread_key_delete(bound_key) && !pthread_key_delete(repeat_key));
    CHECK(!pthread_key_delete(plain_key) && !pthread_key_delete(replacement));
    CHECK(pthread_setspecific(key,&parent_value)==EINVAL && !pthread_getspecific(key));

    /* Exercise both the publication bitmap and the registry fallback.
     * Deleting a key must hide its value even while the node is retained. */
    pthread_key_t boundary[65];
    for(unsigned i=0;i<65;i++){
        CHECK(!pthread_key_create(&boundary[i],NULL));
        CHECK(!pthread_setspecific(boundary[i],&boundary[i]));
        CHECK(pthread_getspecific(boundary[i])==&boundary[i]);
    }
    for(unsigned i=0;i<65;i++){
        CHECK(!pthread_key_delete(boundary[i]));
        CHECK(!pthread_getspecific(boundary[i]));
    }

    expected=args[0].payload;
    pthread_once_t invalid={0};
    CHECK(pthread_once(NULL,Initialize)==EINVAL && pthread_once(&invalid,Initialize)==EINVAL);
    CHECK(pthread_once(&once,NULL)==EINVAL);
    for(unsigned i=0;i<6;i++)CHECK(!pthread_create(&workers[i],NULL,OnceWorker,NULL));
    CHECK(Await(&entered,1) && Await(&once_attempts,6));
    CHECK(initialized==1 && nested_initialized==1 && !published);
    __atomic_store_n(&release_once,1,__ATOMIC_RELEASE);WakeWord(&release_once,~0u);
    for(unsigned i=0;i<6;i++){
        void *result=NULL;CHECK(!pthread_join(workers[i],&result));
        CHECK(__builtin_cheri_equal_exact(result,expected));
    }
    CHECK(!pthread_once(&once,MustNotRun) && !pthread_once(&nested,MustNotRun));
    CHECK(initialized==1 && nested_initialized==1 && !failed);
    for(unsigned i=0;i<6;i++)CHECK(!pthread_create(&workers[i],NULL,AbortWorker,NULL));
    CHECK(Await(&abort_entered,1) && Await(&abort_attempts,6));
    __atomic_store_n(&release_abort,1,__ATOMIC_RELEASE);WakeWord(&release_abort,~0u);
    for(unsigned i=0;i<6;i++){
        void *result=NULL;CHECK(!pthread_join(workers[i],&result));
        CHECK(__builtin_cheri_equal_exact(result,expected));
    }
    CHECK(outer_count==2 && inner_count==2 && after_abort==5 && !failed);
    CHECK(!pthread_once(&abort_outer,MustNotRun) && !pthread_once(&abort_inner,MustNotRun));
    puts("newlib Exec pthread keys, destructor iterations and once publication/retry passed");
    return 1;
}
