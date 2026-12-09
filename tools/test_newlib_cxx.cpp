#include <spiceos/exec_startup.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <expected>
#include <memory>
#include <mutex>
#include <new>
#include <span>
#include <typeinfo>
#include <vector>
#define CHECK(c) do{if(!(c)){std::fprintf(stderr,"newlib check failed: C++ %s\n",#c);return 0;}}while(0)
extern "C" void NewlibCxxStaticDone(unsigned);
static unsigned constructed,alive;
struct Lifetime {
    unsigned id;
    std::unique_ptr<unsigned> value;
    explicit Lifetime(unsigned n):id(n),value(std::make_unique<unsigned>(n)){constructed++;}
    ~Lifetime(){if(!value||*value!=id)std::puts("newlib check failed: C++ static payload");NewlibCxxStaticDone(id);}
};
static Lifetime global(1);
static Lifetime &Singleton(){static Lifetime local(2);return local;}
static void Marker(){}
struct Object {unsigned key;void *data;void (*code)();std::uintptr_t integer;};
struct alignas(256) Aligned {
    void *payload;
    explicit Aligned(void *p=nullptr):payload(p){alive++;}
    ~Aligned(){alive--;}
};
static bool Same(const void *a,const void *b){return __builtin_cheri_equal_exact(a,b);}

struct Synchronization {
    std::mutex mutex;
    std::condition_variable changed;
    bool ready = false;
};

static void* PublishReady(void* argument)
{
    auto& sync = *static_cast<Synchronization*>(argument);
    std::lock_guard lock(sync.mutex);
    sync.ready = true;
    sync.changed.notify_one();
    return argument;
}

static int TestSynchronization()
{
    using namespace std::chrono;
    Synchronization sync;
    std::unique_lock lock(sync.mutex);
    pthread_t thread;
    CHECK(!pthread_create(&thread,nullptr,PublishReady,&sync));
    sync.changed.wait(lock,[&]{return sync.ready;});
    CHECK(lock.owns_lock());
    auto start = steady_clock::now();
    CHECK(!sync.changed.wait_for(lock,milliseconds(3),[]{return false;}));
    CHECK(steady_clock::now()-start>=milliseconds(3));
    lock.unlock();
    void* result = nullptr;
    CHECK(!pthread_join(thread,&result) && Same(result,&sync));
    std::recursive_mutex recursive;
    recursive.lock();
    CHECK(recursive.try_lock());
    recursive.unlock();
    recursive.unlock();
    std::once_flag once;
    unsigned calls = 0;
    std::call_once(once,[&]{++calls;});
    std::call_once(once,[&]{++calls;});
    CHECK(calls==1);
    std::puts("newlib C++ mutexes, condition variables, clocks and once passed");
    return 1;
}

struct RttiBase {
    virtual ~RttiBase() = default;
    unsigned base = 17;
};

struct RttiSide {
    virtual ~RttiSide() = default;
    unsigned side = 23;
};

struct RttiDerived : RttiBase, RttiSide { };
struct RttiVirtual : virtual RttiBase, RttiSide { };

[[gnu::noinline]] static int TestRtti(RttiBase* base, bool virtual_base)
{
    CHECK(base->base==17);
    RttiSide* side = dynamic_cast<RttiSide*>(base);
    CHECK(side && __builtin_cheri_tag_get(side) && side->side==23);
    if(virtual_base){
        CHECK(typeid(*base)==typeid(RttiVirtual));
        auto* derived = dynamic_cast<RttiVirtual*>(side);
        CHECK(derived && __builtin_cheri_tag_get(derived));
        CHECK(static_cast<RttiBase*>(derived)==base);
        CHECK(!dynamic_cast<RttiDerived*>(base));
    }else{
        CHECK(typeid(*base)==typeid(RttiDerived));
        auto* derived = dynamic_cast<RttiDerived*>(side);
        CHECK(derived && __builtin_cheri_tag_get(derived));
        CHECK(static_cast<RttiBase*>(derived)==base);
        CHECK(!dynamic_cast<RttiVirtual*>(base));
    }
    return 1;
}

extern "C" int NewlibCxxSelfTest()
{
    static_assert(sizeof(void *)==16&&alignof(void *)==16);
    static_assert(std::atomic<std::uint64_t>::is_always_lock_free);
    CHECK(SpiceOSNewlibTaskInit());
    CHECK(SpiceOSNewlibRunMain(0,nullptr,nullptr)==-1);
    CHECK(constructed==1&&global.value&&*global.value==1);
    Lifetime &local=Singleton();CHECK(&Singleton()==&local&&constructed==2&&*local.value==2);
    auto storage=std::make_unique<std::array<unsigned char,16*97>>();
    std::vector<void *> pointers;
    for(unsigned i=0;i<97;i++){
        void *p=__builtin_cheri_bounds_set_exact(storage->data()+i*16,16);
        CHECK(__builtin_cheri_tag_get(p));pointers.push_back(p);
    }
    pointers.reserve(512);
    for(unsigned i=0;i<97;i++)CHECK(Same(pointers[i],__builtin_cheri_bounds_set_exact(storage->data()+i*16,16)));
    std::array<unsigned,97> keys;
    for(unsigned i=0;i<keys.size();i++)keys[i]=(i*37)%keys.size();
    std::sort(keys.begin(),keys.end());
    for(unsigned i=0;i<keys.size();i++)CHECK(keys[i]==i);
    std::vector<Object> objects;
    for(unsigned i=0;i<97;i++){
        unsigned key=(i*37)%97;
        objects.push_back({key,pointers[key],Marker,reinterpret_cast<std::uintptr_t>(pointers[(key+1)%97])});
    }
    std::sort(objects.begin(),objects.end(),[](const Object &a,const Object &b){return a.key<b.key;});
    for(unsigned i=0;i<97;i++){
        const auto &p=objects[i];CHECK(p.key==i&&Same(p.data,pointers[i]));
        CHECK(Same(reinterpret_cast<void *>(p.code),reinterpret_cast<void *>(Marker)));
        CHECK(Same(reinterpret_cast<void *>(p.integer),pointers[(i+1)%97]));
    }
    std::span<Object> view(objects);CHECK(view.size()==97&&view.back().key==96);
    {
        auto one=std::make_unique<Aligned>(pointers[0]);
        CHECK(__builtin_cheri_address_get(one.get())%alignof(Aligned)==0&&Same(one->payload,pointers[0]));
        auto many=new Aligned[3];CHECK(__builtin_cheri_address_get(many)%alignof(Aligned)==0&&alive==4);
        for(unsigned i=0;i<3;i++)many[i].payload=pointers[i];
        for(unsigned i=0;i<3;i++)CHECK(Same(many[i].payload,pointers[i]));
        delete[] many;CHECK(alive==1);
        std::allocator<Aligned> allocator;
        auto two=allocator.allocate(2);CHECK(__builtin_cheri_address_get(two)%alignof(Aligned)==0);
        std::construct_at(two,pointers[3]);std::construct_at(two+1,pointers[4]);
        CHECK(alive==3&&Same(two[1].payload,pointers[4]));
        std::destroy_n(two,2);allocator.deallocate(two,2);CHECK(alive==1);
    }
    CHECK(alive==0);
    void *zero=::operator new(0,std::nothrow);CHECK(zero);::operator delete(zero);
    volatile std::size_t impossible=SIZE_MAX;
    CHECK(!::operator new(impossible,std::nothrow));
    CHECK(!::operator new[](impossible,std::align_val_t(256),std::nothrow));
    auto aligned=::operator new(19,std::align_val_t(256),std::nothrow);
    CHECK(aligned&&__builtin_cheri_address_get(aligned)%256==0);
    ::operator delete(aligned,std::align_val_t(256),std::nothrow);
    std::expected<unsigned,unsigned> expected=42;CHECK(expected.has_value()&&*expected==42);
    expected=std::unexpected(19u);CHECK(!expected.has_value()&&expected.error()==19);
    std::atomic<std::uint64_t> value{3};CHECK(value.fetch_add(4)==3&&value.load()==7);
    CHECK(TestSynchronization());
    RttiDerived derived;
    RttiVirtual virtual_derived;
    CHECK(TestRtti(&derived,false) && TestRtti(&virtual_derived,true));
    std::puts("newlib C++ RTTI and capability-preserving dynamic casts passed");
    std::puts("newlib C++ containers, capability copies and aligned allocation passed");
    return 1;
}
